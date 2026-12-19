/*
 * (C) 2026 see Authors.txt
 *
 * This file is part of MPC-HC.
 *
 * MPC-HC is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 *
 * MPC-HC is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 *
 */

#include "PlayerCore.h"

#include "../platform/AppleFrameProcessor.h"

#include <QDir>
#include <QFileInfo>
#include <QLocale>
#include <QUrl>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <limits>
#include <mutex>

extern "C" {
#include <libavdevice/avdevice.h>
#include <libavfilter/avfilter.h>
#include <libavfilter/buffersink.h>
#include <libavfilter/buffersrc.h>
#include <libavutil/avutil.h>
#include <libavutil/channel_layout.h>
#include <libavutil/display.h>
#include <libavutil/hwcontext.h>
#include <libavutil/opt.h>
#include <libavutil/pixdesc.h>
}

namespace
{
    constexpr double kNoSeekTarget = -std::numeric_limits<double>::infinity();
    constexpr int64_t kMaxQueueBytes = 64 * 1024 * 1024;
    constexpr size_t kMinVideoPackets = 60;
    constexpr size_t kMinAudioPackets = 100;

    QString errorString(int code)
    {
        char buffer[AV_ERROR_MAX_STRING_SIZE] = {};
        av_strerror(code, buffer, sizeof(buffer));
        return QString::fromUtf8(buffer);
    }

    QString tag(const AVDictionary* dict, const char* key)
    {
        const AVDictionaryEntry* entry = av_dict_get(dict, key, nullptr, 0);
        return entry ? QString::fromUtf8(entry->value) : QString();
    }

    bool languageMatches(const QString& streamLanguage, const QString& wanted)
    {
        if (streamLanguage.isEmpty() || wanted.isEmpty()) {
            return false;
        }
        if (streamLanguage.compare(wanted, Qt::CaseInsensitive) == 0) {
            return true;
        }
        const QLocale::Language a = QLocale::codeToLanguage(streamLanguage.toLower(), QLocale::AnyLanguageCode);
        const QLocale::Language b = QLocale::codeToLanguage(wanted.toLower(), QLocale::AnyLanguageCode);
        return a != QLocale::AnyLanguage && a == b;
    }

    QString languageName(const QString& code)
    {
        if (code.isEmpty() || code == QLatin1String("und")) {
            return QString();
        }
        const QLocale::Language language = QLocale::codeToLanguage(code.toLower(), QLocale::AnyLanguageCode);
        if (language == QLocale::AnyLanguage) {
            return code;
        }
        return QLocale::languageToString(language);
    }

    QString formatDuration(double seconds)
    {
        const qint64 total = qint64(seconds + 0.5);
        return QStringLiteral("%1:%2:%3")
               .arg(total / 3600, 2, 10, QLatin1Char('0'))
               .arg((total / 60) % 60, 2, 10, QLatin1Char('0'))
               .arg(total % 60, 2, 10, QLatin1Char('0'));
    }

    QString describeStream(const AVStream* stream)
    {
        QString result;
        AVCodecContext* ctx = avcodec_alloc_context3(nullptr);
        if (ctx && avcodec_parameters_to_context(ctx, stream->codecpar) >= 0) {
            char buffer[512] = {};
            avcodec_string(buffer, sizeof(buffer), ctx, 0);
            result = QString::fromUtf8(buffer);
            // Drop the leading "Video: " / "Audio: " type prefix.
            const int colon = int(result.indexOf(QLatin1String(": ")));
            if (colon > 0 && colon < 12) {
                result = result.mid(colon + 2);
            }
        }
        avcodec_free_context(&ctx);
        return result;
    }

    int streamRotation(const AVStream* stream)
    {
        const AVPacketSideData* sideData = av_packet_side_data_get(stream->codecpar->coded_side_data,
                                                                   stream->codecpar->nb_coded_side_data,
                                                                   AV_PKT_DATA_DISPLAYMATRIX);
        if (!sideData || sideData->size < 9 * sizeof(int32_t)) {
            return 0;
        }
        // av_display_rotation_get() returns a counter-clockwise angle.
        const double angle = -av_display_rotation_get(reinterpret_cast<const int32_t*>(sideData->data));
        if (std::isnan(angle)) {
            return 0;
        }
        int rotation = int(std::lround(angle / 90.0)) * 90 % 360;
        if (rotation < 0) {
            rotation += 360;
        }
        return rotation;
    }

    bool isFontAttachment(const AVStream* stream)
    {
        if (stream->codecpar->codec_type != AVMEDIA_TYPE_ATTACHMENT || stream->codecpar->extradata_size <= 0) {
            return false;
        }
        if (stream->codecpar->codec_id == AV_CODEC_ID_TTF || stream->codecpar->codec_id == AV_CODEC_ID_OTF) {
            return true;
        }
        const QString mime = tag(stream->metadata, "mimetype").toLower();
        return mime.contains(QLatin1String("font")) || mime.contains(QLatin1String("truetype"))
               || mime.contains(QLatin1String("opentype"));
    }

    // atempo accepts factors in [0.5, 100]; chain several for slower rates.
    // The first error printed by FFmpeg on the calling thread since the
    // variable was cleared; this is how
    // the reason for a rejected filter chain gets to the user.
    thread_local QByteArray t_lastLogError;

    void logCallback(void* avcl, int level, const char* format, va_list arguments)
    {
        // Only the first message of an attempt: the later ones just say
        // that the graph as a whole could not be built.
        if (level <= AV_LOG_ERROR && t_lastLogError.isEmpty()) {
            va_list copy;
            va_copy(copy, arguments);
            char line[512];
            vsnprintf(line, sizeof(line), format, copy);
            va_end(copy);
            t_lastLogError = QByteArray(line).trimmed();
        }
        av_log_default_callback(avcl, level, format, arguments);
    }

    void installLogCallback()
    {
        static std::once_flag once;
        std::call_once(once, [] {
            av_log_set_callback(logCallback);
            avdevice_register_all();
        });
    }

    QString lastLogError()
    {
        return t_lastLogError.isEmpty() ? QStringLiteral("invalid filter chain") : QString::fromUtf8(t_lastLogError);
    }

    QString tempoFilters(double speed)
    {
        QStringList filters;
        while (speed < 0.5) {
            filters << QStringLiteral("atempo=0.5");
            speed /= 0.5;
        }
        if (std::abs(speed - 1.0) > 1e-6) {
            filters << QStringLiteral("atempo=%1").arg(speed, 0, 'f', 6);
        }
        return filters.join(QLatin1Char(','));
    }
}

QString TrackInfo::displayName() const
{
    QStringList parts;
    if (!title.isEmpty()) {
        parts << title;
    }
    const QString lang = languageName(language);
    if (!lang.isEmpty()) {
        parts << (parts.isEmpty() ? lang : QStringLiteral("[%1]").arg(lang));
    }
    QString name = parts.join(QLatin1Char(' '));
    if (name.isEmpty()) {
        name = isExternal ? QStringLiteral("External") : QStringLiteral("Track %1").arg(streamIndex);
    }
    QStringList extra;
    if (!details.isEmpty()) {
        extra << details;
    }
    if (isDefault) {
        extra << QStringLiteral("default");
    }
    if (isForced) {
        extra << QStringLiteral("forced");
    }
    if (!extra.isEmpty()) {
        name += QStringLiteral(" (%1)").arg(extra.join(QStringLiteral(", ")));
    }
    return name;
}

PlayerCore::PlayerCore(QObject* parent)
    : QObject(parent)
    , m_audio(&m_clock)
    , m_videoFrames(4)
{
    installLogCallback();
    m_pendingSeek.store(std::numeric_limits<double>::quiet_NaN());
    m_refreshTimer.setTimerType(Qt::PreciseTimer);
    m_refreshTimer.setSingleShot(true);
    connect(&m_refreshTimer, &QTimer::timeout, this, &PlayerCore::refresh);
}

PlayerCore::~PlayerCore()
{
    m_sink = nullptr;
    close();
}

// ---------------------------------------------------------------------------
// Public control interface (GUI thread)
// ---------------------------------------------------------------------------

void PlayerCore::open(const QString& url, const OpenOptions& options)
{
    close();

    m_url = url;
    m_subtitleEncoding = options.subtitleEncoding;
    m_abort.store(false);
    m_pendingSeek.store(std::numeric_limits<double>::quiet_NaN());
    m_generation++;
    setState(Opening);
    m_demuxThread = std::thread(&PlayerCore::demuxLoop, this, url, options, m_generation);
}

void PlayerCore::close()
{
    m_generation++;
    m_refreshTimer.stop();

    if (m_demuxThread.joinable()) {
        m_abort.store(true);
        wakeDemuxer();
        m_demuxThread.join();
    }
    if (m_scanThread.joinable()) {
        m_scanAbort.store(true);
        m_scanThread.join();
    }
    m_scanStarted = false;
    m_audio.stop();
    m_subtitles.reset();
    m_videoFrames.flush();

    m_clock.setPaused(true);
    m_clock.setHold(false);
    m_speed.store(1.0);
    m_clock.setSpeed(1.0);
    m_clock.set(0.0);

    m_url.clear();
    m_duration = 0.0;
    m_startTime = 0.0;
    m_seekable = false;
    m_hasVideo = false;
    m_hasAudio = false;
    m_videoIsStill = false;
    m_videoSize = QSize();
    m_frameRate = 0.0;
    m_rotation = 0;
    m_videoTracks.clear();
    m_audioTracks.clear();
    m_subtitleTracks.clear();
    m_chapters.clear();
    m_currentAudio = -1;
    m_currentSubtitle = -1;
    m_mediaInfo.clear();
    m_metadata.clear();
    m_stepPending = false;
    m_stepped = false;
    m_atEnd = false;
    m_eofSerial = -1;
    m_droppedFrames.store(0);
    m_decodedFrames.store(0);
    m_hwActive.store(false);
    m_deinterlaceActive.store(false);
    m_appleSuperResolutionActive.store(false);
    m_appleInterpolationActive.store(false);

    if (m_sink) {
        m_sink->clearFrame();
    }
    setState(Closed);
}

void PlayerCore::play()
{
    if (!isOpen()) {
        return;
    }
    if (m_atEnd) {
        seek(0.0);
    }
    if (m_stepped) {
        // Frame stepping moved the clock ahead of the queued audio.
        m_audio.resync();
        m_stepped = false;
    }
    m_stepPending = false;
    m_clock.setPaused(false);
    setState(Playing);
    m_refreshTimer.start(0);
}

void PlayerCore::pause()
{
    if (!isOpen()) {
        return;
    }
    m_clock.setPaused(true);
    setState(Paused);
}

void PlayerCore::togglePlayPause()
{
    if (m_state == Playing) {
        pause();
    } else {
        play();
    }
}

void PlayerCore::stop()
{
    if (!isOpen()) {
        return;
    }
    m_clock.setPaused(true);
    seek(0.0);
    setState(Stopped);
}

double PlayerCore::position() const
{
    double pts = m_pendingSeek.load();
    if (std::isnan(pts)) {
        pts = m_clock.get();
    }
    const double position = pts - m_startTime;
    if (m_duration > 0.0) {
        return std::clamp(position, 0.0, m_duration);
    }
    return std::max(position, 0.0);
}

void PlayerCore::seek(double position, bool accurate)
{
    if (!isOpen() || !m_seekable) {
        return;
    }
    const double current = this->position();
    if (m_duration > 0.0) {
        position = std::clamp(position, 0.0, m_duration);
    }
    const double target = std::max(position, 0.0) + m_startTime;
    {
        std::lock_guard<std::mutex> lock(m_demuxMutex);
        m_seekRequest.pending = true;
        m_seekRequest.target = target;
        m_seekRequest.accurate = accurate;
        m_seekRequest.direction = position >= current ? 1 : -1;
        m_pendingSeek.store(target);
    }
    m_demuxCond.notify_all();

    m_atEnd = false;
    m_stepped = false;
    m_stepPending = false;
    if (m_state == Stopped) {
        setState(Paused);
    }
    m_refreshTimer.start(0);
}

void PlayerCore::seekRelative(double delta, bool accurate)
{
    seek(position() + delta, accurate);
}

void PlayerCore::stepFrame()
{
    if (!isOpen() || !m_hasVideo || m_videoIsStill) {
        return;
    }
    if (m_state != Paused) {
        m_clock.setPaused(true);
        setState(Paused);
    }
    m_stepPending = true;
    m_refreshTimer.start(0);
}

void PlayerCore::stepFrameBack()
{
    if (!isOpen() || !m_hasVideo || m_videoIsStill || !m_seekable) {
        return;
    }
    if (m_state != Paused) {
        m_clock.setPaused(true);
        setState(Paused);
    }
    const double target = m_lastFramePts - m_lastFrameDuration * 0.5 - m_startTime;
    seek(target, true);
}

void PlayerCore::setSpeed(double speed)
{
    speed = std::clamp(speed, 0.125, 16.0);
    m_speed.store(speed);
    // With audio the clock follows the speed of the samples being played.
    if (!m_hasAudio || m_audioDoneSerial.load() == m_serial.load()) {
        m_clock.setSpeed(speed);
    }
}

void PlayerCore::setAppleEnhancement(bool superResolution, bool frameInterpolation)
{
    m_appleSuperResolution.store(superResolution);
    m_appleInterpolation.store(frameInterpolation);
    if (!superResolution) {
        m_appleSuperResolutionActive.store(false);
    }
    if (!frameInterpolation) {
        m_appleInterpolationActive.store(false);
    }
}

QSize PlayerCore::codedVideoSize() const
{
    if (!isOpen() || !m_videoStream) {
        return QSize();
    }
    return QSize(m_videoStream->codecpar->width, m_videoStream->codecpar->height);
}

int PlayerCore::videoBitDepth() const
{
    if (!isOpen() || !m_videoStream) {
        return 0;
    }
    const AVPixFmtDescriptor* desc = av_pix_fmt_desc_get(AVPixelFormat(m_videoStream->codecpar->format));
    return desc ? desc->comp[0].depth : 0;
}

void PlayerCore::setChannelMapping(bool enabled, const QStringList& left, const QStringList& right)
{
    {
        std::lock_guard<std::mutex> lock(m_filterMutex);
        if (m_mappingEnabled == enabled && m_mappingLeft == left && m_mappingRight == right) {
            return;
        }
        m_mappingEnabled = enabled;
        m_mappingLeft = left;
        m_mappingRight = right;
    }
    m_audioFilterGeneration++;
}

// A second demuxer runs over the file and feeds the text subtitle packets
// to the tracks; lines that playback has already delivered are recognized
// by the subtitle storage and skipped.
void PlayerCore::loadAllSubtitles()
{
    if (!isOpen() || !m_isLocalFile || !m_hasTextSubtitles || m_scanStarted) {
        return;
    }
    QMap<int, int> tracks; // stream index -> subtitle track
    for (const auto& entry : m_subtitleStreams) {
        if (entry.second.isText) {
            tracks.insert(entry.first, entry.second.track);
        }
    }
    if (tracks.isEmpty()) {
        return;
    }
    m_scanStarted = true;
    m_scanAbort.store(false);
    const QByteArray url = m_url.toUtf8();
    m_scanThread = std::thread([this, url, tracks] {
        AVFormatContext* fmt = avformat_alloc_context();
        fmt->interrupt_callback.callback = [](void* opaque) -> int {
            return static_cast<PlayerCore*>(opaque)->m_scanAbort.load() ? 1 : 0;
        };
        fmt->interrupt_callback.opaque = this;
        AVDictionary* formatOptions = nullptr;
        av_dict_set(&formatOptions, "safe", "0", 0);
        const int opened = avformat_open_input(&fmt, url.constData(), nullptr, &formatOptions);
        av_dict_free(&formatOptions);
        if (opened < 0) {
            return;
        }
        std::map<int, AVCodecContext*> decoders;
        if (avformat_find_stream_info(fmt, nullptr) >= 0) {
            for (unsigned i = 0; i < fmt->nb_streams; i++) {
                AVStream* stream = fmt->streams[i];
                stream->discard = AVDISCARD_ALL;
                if (!tracks.contains(int(i)) || stream->codecpar->codec_type != AVMEDIA_TYPE_SUBTITLE) {
                    continue;
                }
                const AVCodec* codec = avcodec_find_decoder(stream->codecpar->codec_id);
                AVCodecContext* ctx = codec ? avcodec_alloc_context3(codec) : nullptr;
                if (!ctx) {
                    continue;
                }
                ctx->pkt_timebase = stream->time_base;
                if (avcodec_parameters_to_context(ctx, stream->codecpar) < 0 || avcodec_open2(ctx, codec, nullptr) < 0) {
                    avcodec_free_context(&ctx);
                    continue;
                }
                stream->discard = AVDISCARD_DEFAULT;
                decoders[int(i)] = ctx;
            }
        }
        AVPacket* pkt = av_packet_alloc();
        while (!decoders.empty() && !m_scanAbort.load() && av_read_frame(fmt, pkt) >= 0) {
            const auto it = decoders.find(pkt->stream_index);
            if (it != decoders.end()) {
                AVStream* stream = fmt->streams[pkt->stream_index];
                AVSubtitle subtitle;
                int got = 0;
                if (avcodec_decode_subtitle2(it->second, &subtitle, &got, pkt) >= 0 && got) {
                    const qint64 ptsMs = subtitle.pts != AV_NOPTS_VALUE
                                         ? subtitle.pts / 1000
                                         : av_rescale_q(pkt->pts, stream->time_base, { 1, 1000 });
                    const qint64 durationMs = av_rescale_q(pkt->duration, stream->time_base, { 1, 1000 });
                    m_subtitles.process(tracks.value(pkt->stream_index), subtitle, ptsMs, durationMs);
                    avsubtitle_free(&subtitle);
                }
            }
            av_packet_unref(pkt);
        }
        av_packet_free(&pkt);
        for (auto& entry : decoders) {
            avcodec_free_context(&entry.second);
        }
        avformat_close_input(&fmt);
    });
}

void PlayerCore::setVideoFilters(const QString& chain)
{
    {
        std::lock_guard<std::mutex> lock(m_filterMutex);
        if (m_videoFilters == chain.trimmed()) {
            return;
        }
        m_videoFilters = chain.trimmed();
    }
    m_videoFilterGeneration++;
}

void PlayerCore::setAudioFilters(const QString& chain)
{
    {
        std::lock_guard<std::mutex> lock(m_filterMutex);
        if (m_audioFilters == chain.trimmed()) {
            return;
        }
        m_audioFilters = chain.trimmed();
    }
    m_audioFilterGeneration++;
}

QString PlayerCore::checkFilters(const QString& chain, bool video)
{
    if (chain.trimmed().isEmpty()) {
        return QString();
    }
    installLogCallback();
    t_lastLogError.clear();

    AVFilterGraph* graph = avfilter_graph_alloc();
    AVFilterContext* source = nullptr;
    AVFilterContext* sink = nullptr;
    AVFilterInOut* outputs = avfilter_inout_alloc();
    AVFilterInOut* inputs = avfilter_inout_alloc();
    bool ok = false;
    do {
        const QByteArray args = video
                                ? QByteArray("video_size=1280x720:pix_fmt=") + QByteArray::number(int(AV_PIX_FMT_YUV420P))
                                + ":time_base=1/1000000:pixel_aspect=1/1"
                                : QByteArray("time_base=1/48000:sample_rate=48000:sample_fmt=fltp:channel_layout=stereo");
        if (avfilter_graph_create_filter(&source, avfilter_get_by_name(video ? "buffer" : "abuffer"), "in",
                                         args.constData(), nullptr, graph) < 0
                || avfilter_graph_create_filter(&sink, avfilter_get_by_name(video ? "buffersink" : "abuffersink"), "out",
                                                nullptr, nullptr, graph) < 0) {
            break;
        }
        outputs->name = av_strdup("in");
        outputs->filter_ctx = source;
        outputs->pad_idx = 0;
        outputs->next = nullptr;
        inputs->name = av_strdup("out");
        inputs->filter_ctx = sink;
        inputs->pad_idx = 0;
        inputs->next = nullptr;
        if (avfilter_graph_parse_ptr(graph, chain.trimmed().toUtf8().constData(), &inputs, &outputs, nullptr) < 0
                || avfilter_graph_config(graph, nullptr) < 0) {
            break;
        }
        ok = true;
    } while (false);
    avfilter_inout_free(&inputs);
    avfilter_inout_free(&outputs);
    avfilter_graph_free(&graph);
    return ok ? QString() : lastLogError();
}

void PlayerCore::setAudioNormalize(bool enabled)
{
    m_audioNormalize.store(enabled);
    m_audioFilterGeneration++;
}

void PlayerCore::setAudioBoost(double gain)
{
    m_audioBoost.store(std::clamp(gain, 1.0, 10.0));
    m_audioFilterGeneration++;
}

void PlayerCore::setMultichannelAudio(bool enabled)
{
    m_audio.setMultichannel(enabled);
    if (isOpen() && m_hasAudio) {
        m_audio.restart();
    }
}

void PlayerCore::selectAudioTrack(int index)
{
    if (!isOpen() || index < 0 || index >= m_audioTracks.size() || index == m_currentAudio) {
        return;
    }
    m_currentAudio = index;
    {
        std::lock_guard<std::mutex> lock(m_demuxMutex);
        m_audioSwitchRequest = m_audioTracks[index].streamIndex;
    }
    m_demuxCond.notify_all();
}

void PlayerCore::selectSubtitleTrack(int index)
{
    if (index < 0 || index >= m_subtitleTracks.size()) {
        index = -1;
    }
    m_currentSubtitle = index;
    m_subtitles.select(index < 0 ? -1 : m_subtitleTracks[index].subtitleTrack);
}

bool PlayerCore::loadSubtitleFile(const QString& path)
{
    if (!isOpen()) {
        return false;
    }
    QString title;
    const int track = m_subtitles.loadExternal(path, m_subtitleEncoding, &title);
    if (track < 0) {
        return false;
    }
    TrackInfo info;
    info.subtitleTrack = track;
    info.title = title;
    info.isExternal = true;
    m_subtitleTracks.push_back(info);
    selectSubtitleTrack(int(m_subtitleTracks.size()) - 1);
    emit tracksChanged();
    return true;
}

bool PlayerCore::renderSubtitles(double framePts, QSize frameSize, QSize storageSize, QImage& image)
{
    double time = framePts - m_subtitleDelay;
    if (m_currentSubtitle >= 0 && m_currentSubtitle < m_subtitleTracks.size()
            && m_subtitleTracks[m_currentSubtitle].isExternal) {
        // External files are timed relative to the start of the video.
        time -= m_startTime;
    }
    return m_subtitles.render(time, frameSize, storageSize, image);
}

bool PlayerCore::stepSubtitle(int movement)
{
    if (!isOpen() || m_currentSubtitle < 0) {
        return false;
    }
    const bool external = m_subtitleTracks[m_currentSubtitle].isExternal;
    const double offset = external ? 0.0 : m_startTime;
    double target = 0.0;
    if (!m_subtitles.step(position() + offset - m_subtitleDelay, movement, target)) {
        return false;
    }
    seek(target - offset + m_subtitleDelay, true);
    return true;
}

double PlayerCore::subtitleTimeOffset() const
{
    if (!isOpen() || m_currentSubtitle < 0 || m_currentSubtitle >= m_subtitleTracks.size()) {
        return 0.0;
    }
    return m_subtitleTracks[m_currentSubtitle].isExternal ? 0.0 : m_startTime;
}

QString PlayerCore::statistics() const
{
    if (!isOpen()) {
        return QString();
    }
    QStringList parts;
    if (m_hasVideo && !m_videoIsStill) {
        parts << QStringLiteral("Video: %1 (%2)").arg(m_videoDecoderName, m_hwActive.load() ? m_hwName : QStringLiteral("software"));
        parts << QStringLiteral("Frames: %1 decoded, %2 dropped").arg(m_decodedFrames.load()).arg(m_droppedFrames.load());
        if (m_deinterlaceActive.load()) {
            parts << QStringLiteral("Deinterlacing");
        }
        if (m_appleSuperResolutionActive.load()) {
            parts << QStringLiteral("Neural upscaling");
        }
        if (m_appleInterpolationActive.load()) {
            parts << QStringLiteral("Neural frame interpolation");
        }
    }
    parts << QStringLiteral("Buffers: V %1 KB, A %2 KB")
          .arg(m_videoPackets.bytes() / 1024)
          .arg(m_audioPackets.bytes() / 1024);
    if (m_hasAudio) {
        const AudioOutput::Format format = m_audio.format();
        if (format.valid()) {
            parts << QStringLiteral("Output: %1 Hz, %2 ch").arg(format.sampleRate).arg(format.channels);
        }
    }
    return parts.join(QStringLiteral("  |  "));
}

void PlayerCore::setState(State state)
{
    if (state != m_state) {
        m_state = state;
        emit stateChanged(state);
    }
}

void PlayerCore::wakeDemuxer()
{
    {
        std::lock_guard<std::mutex> lock(m_demuxMutex);
    }
    m_demuxCond.notify_all();
}

void PlayerCore::onOpened(int generation)
{
    if (generation != m_generation) {
        return;
    }
    m_clock.setPaused(false);
    setState(Playing);
    emit mediaOpened();
    emit tracksChanged();
    m_refreshTimer.start(0);
}

void PlayerCore::onOpenFailed(int generation, const QString& message)
{
    if (generation != m_generation) {
        return;
    }
    close();
    emit openFailed(message);
}

// ---------------------------------------------------------------------------
// Presentation (GUI thread)
// ---------------------------------------------------------------------------

void PlayerCore::refresh()
{
    if (!isOpen()) {
        return;
    }

    const int serial = m_serial.load();
    double nextWake = 0.02;

    auto present = [this](const FrameQueue::Item & item) {
        AVFrame* frame = m_videoFrames.pop();
        if (!frame) {
            return;
        }
        m_lastFramePts = item.pts;
        m_lastFrameDuration = item.duration;
        if (m_sink) {
            const double sar = frame->sample_aspect_ratio.num > 0 ? av_q2d(frame->sample_aspect_ratio) : 1.0;
            m_sink->presentFrame(frame, item.pts, sar, m_rotation);
        } else {
            av_frame_free(&frame);
        }
    };

    for (;;) {
        FrameQueue::Item item;
        if (!m_videoFrames.peek(item)) {
            break;
        }
        if (item.serial != serial) {
            AVFrame* stale = m_videoFrames.pop();
            av_frame_free(&stale);
            continue;
        }
        if (m_videoIsStill) {
            present(item);
            continue;
        }
        if (m_clock.hold()) {
            // First frame after opening or seeking: restart the clock here.
            m_clock.set(item.pts);
            m_clock.setHold(false);
            present(item);
            nextWake = 0.0;
            break;
        }
        if (m_stepPending) {
            m_stepPending = false;
            m_stepped = true;
            m_clock.set(item.pts);
            present(item);
            break;
        }
        if (m_clock.paused()) {
            break;
        }
        const double now = m_clock.get();
        if (item.pts > now) {
            nextWake = std::min(nextWake, (item.pts - now) / std::max(m_clock.speed(), 0.125));
            break;
        }
        FrameQueue::Item next;
        if (m_videoFrames.peek(next, 1) && next.serial == serial && next.pts <= now) {
            // We are late: skip this frame.
            AVFrame* late = m_videoFrames.pop();
            av_frame_free(&late);
            m_droppedFrames++;
            continue;
        }
        present(item);
        nextWake = 0.0;
    }

    if (m_clock.hold()) {
        // No video frame to wait for: start with the audio (or right away).
        const bool videoPending = m_hasVideo && !m_videoIsStill && m_videoDoneSerial.load() != serial;
        if (!videoPending) {
            if (m_hasAudio && m_audioDoneSerial.load() != serial) {
                double first = 0.0;
                if (m_audio.hasData(serial, &first)) {
                    m_clock.set(first + m_audio.delay() - m_audio.latency() * m_speed.load());
                    m_clock.setHold(false);
                }
            } else {
                m_clock.setHold(false);
            }
        }
        nextWake = std::min(nextWake, 0.005);
    }

    if (m_demuxEof.load() && m_eofSerial != serial && !m_clock.hold()) {
        const bool videoDone = !m_hasVideo || m_videoIsStill
                               || (m_videoDoneSerial.load() == serial && m_videoFrames.count() == 0);
        const bool audioDone = !m_hasAudio || (m_audioDoneSerial.load() == serial && m_audio.isEmpty());
        const bool queuesEmpty = m_videoPackets.count() == 0 && m_audioPackets.count() == 0;
        if (videoDone && audioDone && queuesEmpty) {
            m_eofSerial = serial;
            m_atEnd = true;
            m_clock.setPaused(true);
            if (m_duration > 0.0) {
                m_clock.set(m_startTime + m_duration);
            }
            setState(Stopped);
            emit endOfFile();
            if (!isOpen()) {
                return; // a slot closed or replaced the file
            }
        }
    }

    m_refreshTimer.start(std::clamp(int(nextWake * 1000.0), 1, 20));
}

// ---------------------------------------------------------------------------
// Demuxer thread
// ---------------------------------------------------------------------------

void PlayerCore::demuxLoop(QString url, OpenOptions options, int generation)
{
    QString error;
    if (!openInput(url, options, error)) {
        closeInput();
        QMetaObject::invokeMethod(this, [this, generation, error] { onOpenFailed(generation, error); }, Qt::QueuedConnection);
        return;
    }
    QMetaObject::invokeMethod(this, [this, generation] { onOpened(generation); }, Qt::QueuedConnection);

    AVPacket* pkt = av_packet_alloc();

    while (!m_abort.load()) {
        // Pending requests from the GUI thread
        SeekRequest seekRequest;
        int audioSwitch = -1;
        {
            std::lock_guard<std::mutex> lock(m_demuxMutex);
            seekRequest = m_seekRequest;
            m_seekRequest.pending = false;
            audioSwitch = m_audioSwitchRequest;
            m_audioSwitchRequest = -1;
        }
        if (audioSwitch >= 0 && audioSwitch < int(m_fmt->nb_streams)) {
            closeAudioStream();
            if (openAudioStream(audioSwitch) && !seekRequest.pending) {
                seekRequest.pending = true;
                seekRequest.target = m_clock.get();
                seekRequest.accurate = true;
                seekRequest.direction = -1;
            }
        }
        if (seekRequest.pending) {
            performSeek(seekRequest.target, seekRequest.accurate, seekRequest.direction);
        }

        const bool videoActive = m_videoCtx && !m_videoIsStill;
        const bool audioActive = m_audioCtx != nullptr;
        const bool full = m_videoPackets.bytes() + m_audioPackets.bytes() > kMaxQueueBytes
                          || ((!videoActive || m_videoPackets.count() >= kMinVideoPackets)
                              && (!audioActive || m_audioPackets.count() >= kMinAudioPackets)
                              && (videoActive || audioActive));
        if (full || m_demuxEof.load()) {
            std::unique_lock<std::mutex> lock(m_demuxMutex);
            if (!m_seekRequest.pending && m_audioSwitchRequest < 0 && !m_abort.load()) {
                m_demuxCond.wait_for(lock, std::chrono::milliseconds(10));
            }
            continue;
        }

        const int ret = av_read_frame(m_fmt, pkt);
        if (ret < 0) {
            if (m_abort.load()) {
                break;
            }
            if (ret == AVERROR(EAGAIN)) {
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
                continue;
            }
            // End of file or unrecoverable read error: drain the decoders.
            const int serial = m_serial.load();
            if (m_videoCtx && !m_videoIsStill) {
                m_videoPackets.put(nullptr, serial);
            }
            if (m_audioCtx) {
                m_audioPackets.put(nullptr, serial);
            }
            m_demuxEof.store(true);
            continue;
        }

        const int serial = m_serial.load();
        if (m_videoStream && pkt->stream_index == m_videoStream->index && !m_videoIsStill) {
            m_videoPackets.put(pkt, serial);
        } else if (m_audioStream && pkt->stream_index == m_audioStream->index) {
            m_audioPackets.put(pkt, serial);
        } else {
            auto it = m_subtitleStreams.find(pkt->stream_index);
            if (it != m_subtitleStreams.end()) {
                decodeSubtitle(it->second, m_fmt->streams[pkt->stream_index], pkt);
            }
        }
        av_packet_unref(pkt);
    }

    av_packet_free(&pkt);
    closeInput();
}

bool PlayerCore::openInput(const QString& url, const OpenOptions& options, QString& error)
{
    m_fmt = avformat_alloc_context();
    m_fmt->interrupt_callback.callback = [](void* opaque) -> int {
        return static_cast<PlayerCore*>(opaque)->m_abort.load() ? 1 : 0;
    };
    m_fmt->interrupt_callback.opaque = this;

    // "safe=0" lets generated ffconcat scripts (Blu-ray playlists) refer to
    // absolute paths; other demuxers ignore the option.
    AVDictionary* formatOptions = nullptr;
    av_dict_set(&formatOptions, "safe", "0", 0);
    const AVInputFormat* inputFormat = nullptr;
    if (!options.inputFormat.isEmpty()) {
        inputFormat = av_find_input_format(options.inputFormat.constData());
        if (!inputFormat) {
            avformat_free_context(m_fmt);
            m_fmt = nullptr;
            error = tr("This build of FFmpeg has no \"%1\" input device.").arg(QString::fromLatin1(options.inputFormat));
            return false;
        }
        for (auto it = options.inputOptions.begin(); it != options.inputOptions.end(); ++it) {
            av_dict_set(&formatOptions, it.key().toUtf8().constData(), it.value().toUtf8().constData(), 0);
        }
    }
    t_lastLogError.clear();
    int ret = avformat_open_input(&m_fmt, url.toUtf8().constData(), inputFormat, &formatOptions);
    av_dict_free(&formatOptions);
    if (ret < 0) {
        m_fmt = nullptr;
        error = errorString(ret);
        // Devices explain what is wrong (unsupported mode, ...) in the log.
        if (inputFormat && !t_lastLogError.isEmpty()) {
            error += QStringLiteral("\n") + QString::fromUtf8(t_lastLogError);
        }
        return false;
    }
    m_openOptions = options;
    ret = avformat_find_stream_info(m_fmt, nullptr);
    if (ret < 0) {
        error = errorString(ret);
        return false;
    }

    m_startTime = m_fmt->start_time != AV_NOPTS_VALUE ? double(m_fmt->start_time) / AV_TIME_BASE : 0.0;
    m_duration = m_fmt->duration != AV_NOPTS_VALUE && m_fmt->duration > 0 ? double(m_fmt->duration) / AV_TIME_BASE : 0.0;
    // Streams of known length are seekable unless the protocol says otherwise
    // (network protocols such as HLS implement seeking in the demuxer).
    m_seekable = m_duration > 0.0 && !(m_fmt->ctx_flags & AVFMTCTX_UNSEEKABLE);

    {
        const QUrl parsed(url);
        m_isLocalFile = options.inputFormat.isEmpty()
                        && QFileInfo::exists(parsed.isLocalFile() ? parsed.toLocalFile() : url);
    }
    m_hasTextSubtitles = false;
    m_serial.store(1);
    m_demuxEof.store(false);
    m_videoDoneSerial.store(-1);
    m_audioDoneSerial.store(-1);
    {
        std::lock_guard<std::mutex> lock(m_seekTargetMutex);
        m_seekTargetSerial = -1;
    }

    // Embedded fonts must be known before any subtitle track is created.
    m_subtitles.reset();
    m_subtitles.setPlainTextStyle(options.subtitleStyle);
    for (unsigned i = 0; i < m_fmt->nb_streams; i++) {
        const AVStream* stream = m_fmt->streams[i];
        if (isFontAttachment(stream)) {
            m_subtitles.addFont(tag(stream->metadata, "filename").toUtf8(),
                                QByteArray(reinterpret_cast<const char*>(stream->codecpar->extradata),
                                           stream->codecpar->extradata_size));
        }
        m_fmt->streams[i]->discard = AVDISCARD_ALL;
    }

    // Video
    const int videoIndex = av_find_best_stream(m_fmt, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    if (videoIndex >= 0) {
        openVideoStream(videoIndex, options.hwDecoding);
    }

    // Audio: honor the preferred languages, fall back to FFmpeg's choice.
    int audioIndex = -1;
    for (const QString& language : options.audioLanguages) {
        for (unsigned i = 0; i < m_fmt->nb_streams && audioIndex < 0; i++) {
            const AVStream* stream = m_fmt->streams[i];
            if (stream->codecpar->codec_type == AVMEDIA_TYPE_AUDIO
                    && languageMatches(tag(stream->metadata, "language"), language)) {
                audioIndex = int(i);
            }
        }
        if (audioIndex >= 0) {
            break;
        }
    }
    if (audioIndex < 0) {
        audioIndex = av_find_best_stream(m_fmt, AVMEDIA_TYPE_AUDIO, -1, videoIndex, nullptr, 0);
    }
    if (audioIndex >= 0) {
        if (m_audio.start()) {
            openAudioStream(audioIndex);
        }
    }

    if (!m_videoCtx && !m_audioCtx) {
        error = tr("The file contains no playable audio or video streams.");
        return false;
    }

    m_hasVideo = m_videoCtx != nullptr;
    m_hasAudio = m_audioCtx != nullptr;

    openSubtitleStreams(options);
    buildTrackLists(options);
    m_mediaInfo = buildMediaInfo();
    {
        const AVDictionaryEntry* entry = nullptr;
        while ((entry = av_dict_iterate(m_fmt->metadata, entry))) {
            m_metadata.insert(QString::fromUtf8(entry->key).toLower(), QString::fromUtf8(entry->value));
        }
    }

    for (unsigned i = 0; i < m_fmt->nb_chapters; i++) {
        const AVChapter* chapter = m_fmt->chapters[i];
        ChapterInfo info;
        info.start = std::max(0.0, chapter->start * av_q2d(chapter->time_base) - m_startTime);
        info.title = tag(chapter->metadata, "title");
        if (info.title.isEmpty()) {
            info.title = tr("Chapter %1").arg(i + 1);
        }
        m_chapters.push_back(info);
    }

    m_audio.flush(m_serial.load());
    m_clock.setSpeed(m_speed.load());
    m_clock.set(m_startTime);
    m_clock.setHold(true);
    queueAttachedPicture();

    if (options.startPosition > 0.0 && m_seekable && options.startPosition < m_duration - 1.0) {
        performSeek(m_startTime + options.startPosition, true, -1);
    }
    return true;
}

void PlayerCore::closeInput()
{
    closeVideoStream();
    closeAudioStream();
    for (auto& entry : m_subtitleStreams) {
        avcodec_free_context(&entry.second.ctx);
    }
    m_subtitleStreams.clear();
    if (m_fmt) {
        avformat_close_input(&m_fmt);
    }
}

AVPixelFormat PlayerCore::getHwFormat(AVCodecContext* ctx, const AVPixelFormat* formats)
{
    const PlayerCore* self = static_cast<const PlayerCore*>(ctx->opaque);
    for (const AVPixelFormat* format = formats; *format != AV_PIX_FMT_NONE; format++) {
        if (*format == self->m_hwPixFmt) {
            return *format;
        }
    }
    return avcodec_default_get_format(ctx, formats);
}

bool PlayerCore::openVideoStream(int streamIndex, bool hwDecoding)
{
    AVStream* stream = m_fmt->streams[streamIndex];
    const AVCodec* codec = avcodec_find_decoder(stream->codecpar->codec_id);
    if (!codec) {
        return false;
    }
    AVCodecContext* ctx = avcodec_alloc_context3(codec);
    if (avcodec_parameters_to_context(ctx, stream->codecpar) < 0) {
        avcodec_free_context(&ctx);
        return false;
    }
    ctx->pkt_timebase = stream->time_base;
    ctx->opaque = this;
    ctx->thread_count = 0;

    const bool still = (stream->disposition & AV_DISPOSITION_ATTACHED_PIC) != 0;

    m_hwPixFmt = AV_PIX_FMT_NONE;
    m_hwName.clear();
    if (hwDecoding && !still) {
        static const AVHWDeviceType preferred[] = {
            AV_HWDEVICE_TYPE_VIDEOTOOLBOX, AV_HWDEVICE_TYPE_VAAPI, AV_HWDEVICE_TYPE_VDPAU, AV_HWDEVICE_TYPE_CUDA
        };
        for (const AVHWDeviceType type : preferred) {
            for (int i = 0; m_hwPixFmt == AV_PIX_FMT_NONE; i++) {
                const AVCodecHWConfig* config = avcodec_get_hw_config(codec, i);
                if (!config) {
                    break;
                }
                if (config->device_type != type || !(config->methods & AV_CODEC_HW_CONFIG_METHOD_HW_DEVICE_CTX)) {
                    continue;
                }
                if (av_hwdevice_ctx_create(&m_hwDevice, type, nullptr, nullptr, 0) == 0) {
                    m_hwPixFmt = config->pix_fmt;
                    m_hwName = QString::fromLatin1(av_hwdevice_get_type_name(type));
                    ctx->hw_device_ctx = av_buffer_ref(m_hwDevice);
                    ctx->get_format = getHwFormat;
                }
                break;
            }
            if (m_hwPixFmt != AV_PIX_FMT_NONE) {
                break;
            }
        }
    }

    if (avcodec_open2(ctx, codec, nullptr) < 0) {
        avcodec_free_context(&ctx);
        av_buffer_unref(&m_hwDevice);
        return false;
    }

    stream->discard = AVDISCARD_DEFAULT;
    m_videoStream = stream;
    m_videoCtx = ctx;
    m_videoIsStill = still;
    m_videoDecoderName = QString::fromLatin1(codec->name);
    m_rotation = streamRotation(stream);

    const AVRational sar = av_guess_sample_aspect_ratio(m_fmt, stream, nullptr);
    int width = stream->codecpar->width;
    int height = stream->codecpar->height;
    if (sar.num > 0 && sar.den > 0) {
        width = int(std::lround(width * av_q2d(sar)));
    }
    m_videoSize = (m_rotation == 90 || m_rotation == 270) ? QSize(height, width) : QSize(width, height);

    const AVRational rate = av_guess_frame_rate(m_fmt, stream, nullptr);
    m_frameRate = rate.num > 0 && rate.den > 0 ? av_q2d(rate) : 0.0;

    m_videoPackets.setAbort(false);
    m_videoFrames.setAbort(false);
    m_videoThread = std::thread(&PlayerCore::videoLoop, this);
    return true;
}

void PlayerCore::closeVideoStream()
{
    m_videoPackets.setAbort(true);
    m_videoFrames.setAbort(true);
    if (m_videoThread.joinable()) {
        m_videoThread.join();
    }
    m_videoPackets.flush();
    m_videoFrames.flush();
    avcodec_free_context(&m_videoCtx);
    av_buffer_unref(&m_hwDevice);
    if (m_videoStream) {
        m_videoStream->discard = AVDISCARD_ALL;
        m_videoStream = nullptr;
    }
}

bool PlayerCore::openAudioStream(int streamIndex)
{
    AVStream* stream = m_fmt->streams[streamIndex];
    const AVCodec* codec = avcodec_find_decoder(stream->codecpar->codec_id);
    if (!codec) {
        return false;
    }
    AVCodecContext* ctx = avcodec_alloc_context3(codec);
    if (avcodec_parameters_to_context(ctx, stream->codecpar) < 0) {
        avcodec_free_context(&ctx);
        return false;
    }
    ctx->pkt_timebase = stream->time_base;
    if (avcodec_open2(ctx, codec, nullptr) < 0) {
        avcodec_free_context(&ctx);
        return false;
    }

    stream->discard = AVDISCARD_DEFAULT;
    m_audioStream = stream;
    m_audioCtx = ctx;
    m_audioPackets.setAbort(false);
    m_audio.setAbort(false);
    m_audioThread = std::thread(&PlayerCore::audioLoop, this);
    return true;
}

void PlayerCore::closeAudioStream()
{
    m_audioPackets.setAbort(true);
    m_audio.setAbort(true);
    if (m_audioThread.joinable()) {
        m_audioThread.join();
    }
    m_audio.setAbort(false);
    m_audioPackets.flush();
    freeAudioFilter();
    avcodec_free_context(&m_audioCtx);
    if (m_audioStream) {
        m_audioStream->discard = AVDISCARD_ALL;
        m_audioStream = nullptr;
    }
}

void PlayerCore::openSubtitleStreams(const OpenOptions&)
{
    for (unsigned i = 0; i < m_fmt->nb_streams; i++) {
        AVStream* stream = m_fmt->streams[i];
        if (stream->codecpar->codec_type != AVMEDIA_TYPE_SUBTITLE) {
            continue;
        }
        const AVCodec* codec = avcodec_find_decoder(stream->codecpar->codec_id);
        if (!codec) {
            continue;
        }
        AVCodecContext* ctx = avcodec_alloc_context3(codec);
        if (avcodec_parameters_to_context(ctx, stream->codecpar) < 0) {
            avcodec_free_context(&ctx);
            continue;
        }
        ctx->pkt_timebase = stream->time_base;
        if (avcodec_open2(ctx, codec, nullptr) < 0) {
            avcodec_free_context(&ctx);
            continue;
        }

        const AVCodecDescriptor* desc = avcodec_descriptor_get(codec->id);
        SubtitleStream sub;
        sub.ctx = ctx;
        if (desc && (desc->props & AV_CODEC_PROP_TEXT_SUB)) {
            sub.isText = true;
            m_hasTextSubtitles = true;
            const bool styled = codec->id == AV_CODEC_ID_ASS || codec->id == AV_CODEC_ID_SSA;
            sub.track = m_subtitles.addTextTrack(QByteArray(reinterpret_cast<const char*>(ctx->subtitle_header),
                                                            ctx->subtitle_header_size), styled);
        } else {
            QSize size(ctx->width, ctx->height);
            if (size.isEmpty() && m_videoStream) {
                size = QSize(m_videoStream->codecpar->width, m_videoStream->codecpar->height);
            }
            sub.track = m_subtitles.addBitmapTrack(size);
        }
        stream->discard = AVDISCARD_DEFAULT;
        m_subtitleStreams[int(i)] = sub;
    }
}

void PlayerCore::decodeSubtitle(SubtitleStream& sub, AVStream* stream, AVPacket* pkt)
{
    AVSubtitle subtitle;
    int got = 0;
    if (avcodec_decode_subtitle2(sub.ctx, &subtitle, &got, pkt) < 0 || !got) {
        return;
    }
    const qint64 ptsMs = subtitle.pts != AV_NOPTS_VALUE
                         ? subtitle.pts / 1000
                         : av_rescale_q(pkt->pts, stream->time_base, { 1, 1000 });
    const qint64 durationMs = av_rescale_q(pkt->duration, stream->time_base, { 1, 1000 });
    m_subtitles.process(sub.track, subtitle, ptsMs, durationMs);
    avsubtitle_free(&subtitle);
}

void PlayerCore::queueAttachedPicture()
{
    if (!m_videoIsStill || !m_videoStream || !m_videoCtx) {
        return;
    }
    AVPacket* pkt = av_packet_alloc();
    if (av_packet_ref(pkt, &m_videoStream->attached_pic) >= 0) {
        const int serial = m_serial.load();
        m_videoPackets.put(pkt, serial);
        m_videoPackets.put(nullptr, serial);
    }
    av_packet_free(&pkt);
}

// Text subtitles that started before the seek target but are still on screen
// there would be missed, because the demuxer resumes at the target. Read the
// preceding seconds of the file once and keep only the subtitle packets.
void PlayerCore::prerollSubtitles(double target)
{
    constexpr double kPrerollSeconds = 15.0;
    constexpr int64_t kMaxBytes = 96 * 1024 * 1024;

    const int64_t ts = int64_t(std::max(target - kPrerollSeconds, m_startTime) * AV_TIME_BASE);
    if (avformat_seek_file(m_fmt, -1, INT64_MIN, ts, ts, 0) < 0) {
        return;
    }
    for (auto& entry : m_subtitleStreams) {
        avcodec_flush_buffers(entry.second.ctx);
    }
    AVPacket* pkt = av_packet_alloc();
    int64_t bytes = 0;
    while (!m_abort.load() && bytes < kMaxBytes && av_read_frame(m_fmt, pkt) >= 0) {
        const AVStream* stream = m_fmt->streams[pkt->stream_index];
        const int64_t stamp = pkt->pts != AV_NOPTS_VALUE ? pkt->pts : pkt->dts;
        const bool reached = stamp != AV_NOPTS_VALUE && stamp * av_q2d(stream->time_base) >= target;
        const auto it = m_subtitleStreams.find(pkt->stream_index);
        if (it != m_subtitleStreams.end()) {
            if (it->second.isText && !reached) {
                decodeSubtitle(it->second, m_fmt->streams[pkt->stream_index], pkt);
            }
        } else if (reached) {
            av_packet_unref(pkt);
            break;
        }
        bytes += pkt->size;
        av_packet_unref(pkt);
    }
    av_packet_free(&pkt);
}

void PlayerCore::performSeek(double target, bool accurate, int direction)
{
    if (accurate && m_hasTextSubtitles && m_isLocalFile) {
        prerollSubtitles(target);
    }

    const int64_t ts = int64_t(target * AV_TIME_BASE);
    int64_t minTs = INT64_MIN;
    int64_t maxTs = INT64_MAX;
    if (accurate || direction <= 0) {
        maxTs = ts; // land on the key frame at or before the target
    } else {
        minTs = ts; // key frame seek forward
    }
    int ret = avformat_seek_file(m_fmt, -1, minTs, ts, maxTs, 0);
    if (ret < 0) {
        ret = avformat_seek_file(m_fmt, -1, INT64_MIN, ts, INT64_MAX, 0);
    }
    if (ret < 0) {
        m_pendingSeek.store(std::numeric_limits<double>::quiet_NaN());
        return;
    }

    m_videoPackets.flush();
    m_audioPackets.flush();
    const int serial = m_serial.load() + 1;
    {
        std::lock_guard<std::mutex> lock(m_seekTargetMutex);
        m_seekTargetSerial = serial;
        m_seekTarget = accurate ? target : kNoSeekTarget;
    }
    m_serial.store(serial);
    m_videoFrames.flush();
    m_audio.flush(serial);
    m_subtitles.flushBitmaps();
    for (auto& entry : m_subtitleStreams) {
        avcodec_flush_buffers(entry.second.ctx);
    }
    m_demuxEof.store(false);

    m_clock.set(target);
    m_clock.setHold(true);
    {
        // Keep reporting the target if another seek was queued meanwhile.
        std::lock_guard<std::mutex> lock(m_demuxMutex);
        if (!m_seekRequest.pending) {
            m_pendingSeek.store(std::numeric_limits<double>::quiet_NaN());
        }
    }
    queueAttachedPicture();
}

double PlayerCore::seekTargetFor(int serial) const
{
    std::lock_guard<std::mutex> lock(m_seekTargetMutex);
    return serial == m_seekTargetSerial ? m_seekTarget : kNoSeekTarget;
}

void PlayerCore::buildTrackLists(const OpenOptions& options)
{
    for (unsigned i = 0; i < m_fmt->nb_streams; i++) {
        const AVStream* stream = m_fmt->streams[i];
        const AVCodecParameters* par = stream->codecpar;
        TrackInfo info;
        info.streamIndex = int(i);
        info.title = tag(stream->metadata, "title");
        info.language = tag(stream->metadata, "language");
        info.codec = QString::fromLatin1(avcodec_get_name(par->codec_id));
        info.isDefault = (stream->disposition & AV_DISPOSITION_DEFAULT) != 0;
        info.isForced = (stream->disposition & AV_DISPOSITION_FORCED) != 0;

        if (par->codec_type == AVMEDIA_TYPE_VIDEO) {
            if (stream->disposition & AV_DISPOSITION_ATTACHED_PIC) {
                continue;
            }
            info.details = QStringLiteral("%1, %2x%3").arg(info.codec).arg(par->width).arg(par->height);
            m_videoTracks.push_back(info);
        } else if (par->codec_type == AVMEDIA_TYPE_AUDIO) {
            char layout[64] = {};
            av_channel_layout_describe(&par->ch_layout, layout, sizeof(layout));
            info.details = QStringLiteral("%1, %2 Hz, %3").arg(info.codec).arg(par->sample_rate).arg(QString::fromLatin1(layout));
            if (m_audioStream && m_audioStream->index == int(i)) {
                m_currentAudio = int(m_audioTracks.size());
            }
            m_audioTracks.push_back(info);
        } else if (par->codec_type == AVMEDIA_TYPE_SUBTITLE) {
            const auto it = m_subtitleStreams.find(int(i));
            if (it == m_subtitleStreams.end()) {
                continue;
            }
            info.subtitleTrack = it->second.track;
            info.details = info.codec;
            m_subtitleTracks.push_back(info);
        }
    }

    // Subtitle files lying next to a local video file
    int firstExternal = -1;
    if (options.autoloadSubtitles) {
        QString localPath = m_url;
        const QUrl url(m_url);
        if (url.isLocalFile()) {
            localPath = url.toLocalFile();
        }
        const QFileInfo fileInfo(localPath);
        if (fileInfo.exists() && fileInfo.isFile() && m_hasVideo && !m_videoIsStill) {
            static const QStringList extensions = {
                QStringLiteral("srt"), QStringLiteral("ass"), QStringLiteral("ssa"), QStringLiteral("vtt"),
                QStringLiteral("sub"), QStringLiteral("smi"), QStringLiteral("sup"), QStringLiteral("idx")
            };
            const QString base = fileInfo.completeBaseName();
            const QFileInfoList entries = fileInfo.dir().entryInfoList(QDir::Files, QDir::Name);
            for (const QFileInfo& entry : entries) {
                if (!extensions.contains(entry.suffix().toLower()) || !entry.fileName().startsWith(base, Qt::CaseInsensitive)) {
                    continue;
                }
                if (entry.suffix().toLower() == QLatin1String("sub")
                        && QFileInfo::exists(entry.path() + QLatin1Char('/') + entry.completeBaseName() + QStringLiteral(".idx"))) {
                    continue; // VobSub pair, loaded through the .idx file
                }
                QString title;
                const int track = m_subtitles.loadExternal(entry.absoluteFilePath(), options.subtitleEncoding, &title);
                if (track < 0) {
                    continue;
                }
                TrackInfo info;
                info.subtitleTrack = track;
                info.title = title;
                info.isExternal = true;
                // "movie.en.srt" style language suffix
                const QString middle = entry.completeBaseName().mid(base.length()).remove(QLatin1Char('.'));
                if (middle.length() >= 2 && middle.length() <= 3) {
                    info.language = middle.toLower();
                }
                if (firstExternal < 0) {
                    firstExternal = int(m_subtitleTracks.size());
                }
                m_subtitleTracks.push_back(info);
            }
        }
    }

    // Default subtitle: preferred language, then external file, then the
    // track flagged as default, then the first one.
    int selected = -1;
    if (options.subtitlesEnabled && !m_subtitleTracks.isEmpty()) {
        for (const QString& language : options.subtitleLanguages) {
            for (int i = 0; i < m_subtitleTracks.size() && selected < 0; i++) {
                if (languageMatches(m_subtitleTracks[i].language, language)) {
                    selected = i;
                }
            }
            if (selected >= 0) {
                break;
            }
        }
        if (selected < 0) {
            selected = firstExternal;
        }
        for (int i = 0; i < m_subtitleTracks.size() && selected < 0; i++) {
            if (m_subtitleTracks[i].isDefault) {
                selected = i;
            }
        }
        if (selected < 0) {
            selected = 0;
        }
    }
    m_currentSubtitle = selected;
    m_subtitles.select(selected < 0 ? -1 : m_subtitleTracks[selected].subtitleTrack);
}

QString PlayerCore::buildMediaInfo() const
{
    QStringList lines;
    QString name = m_url;
    const QUrl url(m_url);
    if (url.isLocalFile()) {
        name = url.toLocalFile();
    }
    lines << QStringLiteral("General");
    lines << QStringLiteral("Complete name    : %1").arg(name);
    if (m_fmt->iformat) {
        lines << QStringLiteral("Format           : %1").arg(QString::fromUtf8(m_fmt->iformat->long_name ? m_fmt->iformat->long_name : m_fmt->iformat->name));
    }
    const int64_t size = m_fmt->pb ? avio_size(m_fmt->pb) : -1;
    if (size > 0) {
        lines << QStringLiteral("File size        : %1").arg(QLocale().formattedDataSize(size));
    }
    if (m_duration > 0.0) {
        lines << QStringLiteral("Duration         : %1").arg(formatDuration(m_duration));
    }
    if (m_fmt->bit_rate > 0) {
        lines << QStringLiteral("Overall bit rate : %1 kb/s").arg(m_fmt->bit_rate / 1000);
    }
    const AVDictionaryEntry* entry = nullptr;
    while ((entry = av_dict_iterate(m_fmt->metadata, entry))) {
        lines << QStringLiteral("%1 : %2").arg(QString::fromUtf8(entry->key), -16).arg(QString::fromUtf8(entry->value));
    }

    for (unsigned i = 0; i < m_fmt->nb_streams; i++) {
        const AVStream* stream = m_fmt->streams[i];
        const char* type = av_get_media_type_string(stream->codecpar->codec_type);
        QString heading = QString::fromLatin1(type ? type : "unknown");
        if (!heading.isEmpty()) {
            heading[0] = heading[0].toUpper();
        }
        lines << QString();
        lines << QStringLiteral("%1 #%2").arg(heading).arg(i);
        lines << QStringLiteral("Format           : %1").arg(describeStream(stream));
        if (stream->codecpar->codec_type == AVMEDIA_TYPE_VIDEO) {
            const AVRational rate = av_guess_frame_rate(m_fmt, const_cast<AVStream*>(stream), nullptr);
            if (rate.num > 0 && rate.den > 0) {
                lines << QStringLiteral("Frame rate       : %1 fps").arg(av_q2d(rate), 0, 'f', 3);
            }
        }
        const QString language = tag(stream->metadata, "language");
        if (!language.isEmpty()) {
            lines << QStringLiteral("Language         : %1").arg(language);
        }
        const QString title = tag(stream->metadata, "title");
        if (!title.isEmpty()) {
            lines << QStringLiteral("Title            : %1").arg(title);
        }
        QStringList flags;
        if (stream->disposition & AV_DISPOSITION_DEFAULT) {
            flags << QStringLiteral("default");
        }
        if (stream->disposition & AV_DISPOSITION_FORCED) {
            flags << QStringLiteral("forced");
        }
        if (stream->disposition & AV_DISPOSITION_ATTACHED_PIC) {
            flags << QStringLiteral("attached picture");
        }
        if (!flags.isEmpty()) {
            lines << QStringLiteral("Flags            : %1").arg(flags.join(QStringLiteral(", ")));
        }
    }
    return lines.join(QLatin1Char('\n'));
}

// ---------------------------------------------------------------------------
// Video decoder thread
// ---------------------------------------------------------------------------

void PlayerCore::videoLoop()
{
    AVFrame* frame = av_frame_alloc();
    AVFrame* filtered = av_frame_alloc();
    const double timeBase = av_q2d(m_videoStream->time_base);
    const double defaultDuration = m_frameRate > 0.0 ? 1.0 / m_frameRate : 0.04;
    int serial = -1;
    int lateDrops = 0;
    double nextPts = std::numeric_limits<double>::quiet_NaN();

    // Filter graph with the deinterlacer (bwdif) and the user's filter chain,
    // created on demand
    AVFilterGraph* graph = nullptr;
    AVFilterContext* graphSrc = nullptr;
    AVFilterContext* graphSink = nullptr;
    int graphWidth = 0, graphHeight = 0, graphFormat = -1, graphMode = 0;
    AVRational graphSar = { 0, 1 };
    bool graphUser = false;
    int graphUserGeneration = -1;
    bool deinterlacing = false;
    QByteArray userChain;
    int userGeneration = -1;
    bool userFailed = false;

    const auto freeGraph = [&] {
        avfilter_graph_free(&graph);
        graphSrc = nullptr;
        graphSink = nullptr;
    };

    // Neural processing of macOS: the frame in between two decoded frames
    // is generated first, then both are enlarged.
    AppleFrameProcessor apple;
    AVFrame* previousFrame = nullptr;
    double previousPts = 0.0;
    int appleWidth = 0, appleHeight = 0;

    // Mean difference of a sparse grid of luma samples: a cut between two
    // shots must not be "interpolated".
    const auto isSceneChange = [](const AVFrame * a, const AVFrame * b) {
        qint64 sum = 0;
        int count = 0;
        for (int y = 8; y < a->height; y += 16) {
            const uint8_t* rowA = a->data[0] + y * a->linesize[0];
            const uint8_t* rowB = b->data[0] + y * b->linesize[0];
            for (int x = 8; x < a->width; x += 16) {
                sum += std::abs(int(rowA[x]) - int(rowB[x]));
                count++;
            }
        }
        return count > 0 && sum / count > 40;
    };

    const auto deliver = [&](AVFrame * out, double pts, double duration) {
        const bool superResolution = m_appleSuperResolution.load() && !m_videoIsStill;
        const bool interpolation = m_appleInterpolation.load() && !m_videoIsStill;
        if (!superResolution && !interpolation) {
            av_frame_free(&previousFrame);
            m_videoFrames.push(out, pts, duration, serial, m_serial);
            return;
        }
        if (out->width != appleWidth || out->height != appleHeight) {
            apple.reset();
            av_frame_free(&previousFrame);
            appleWidth = out->width;
            appleHeight = out->height;
        }
        // The processors identify frames by their time stamps.
        out->pts = int64_t(std::llround(pts * 1e6));

        AVFrame* middle = nullptr;
        if (interpolation) {
            const double gap = pts - previousPts;
            if (previousFrame && gap > 0.001 && gap < 0.2 && previousFrame->format == out->format
                    && AppleFrameProcessor::acceptsFormat(out->format, out->color_range)
                    && !isSceneChange(previousFrame, out)) {
                middle = apple.interpolate(previousFrame, out);
            }
            av_frame_free(&previousFrame);
            previousFrame = av_frame_clone(out);
        } else {
            av_frame_free(&previousFrame);
        }

        const auto finish = [&](AVFrame * frame, double framePts, double frameDuration) {
            if (superResolution) {
                double factor = 1.0;
                if (AVFrame* enlarged = apple.upscale(frame, &factor)) {
                    // Lets the renderer keep treating the picture as having
                    // its original size (zoom modes, subtitles).
                    av_dict_set(&enlarged->metadata, "mpc-hc-scale", QByteArray::number(factor).constData(), 0);
                    av_frame_free(&frame);
                    frame = enlarged;
                    m_appleSuperResolutionActive.store(true);
                }
            }
            m_videoFrames.push(frame, framePts, frameDuration, serial, m_serial);
        };
        if (middle) {
            m_appleInterpolationActive.store(true);
            const double gap = pts - previousPts;
            finish(middle, previousPts + gap * 0.5, gap * 0.5);
            finish(out, pts, duration * 0.5);
        } else {
            finish(out, pts, duration);
        }
        previousPts = pts;
    };

    // mode: 0 no deinterlacer, 1 interlaced frames only, 2 every frame
    const auto buildGraph = [&](const AVFrame * in, int mode, bool withUser) {
        freeGraph();
        t_lastLogError.clear();
        graph = avfilter_graph_alloc();
        QString args = QStringLiteral("video_size=%1x%2:pix_fmt=%3:time_base=1/1000000:pixel_aspect=%4/%5")
                       .arg(in->width).arg(in->height).arg(in->format)
                       .arg(in->sample_aspect_ratio.num).arg(std::max(in->sample_aspect_ratio.den, 1));
#if LIBAVFILTER_VERSION_INT >= AV_VERSION_INT(10, 1, 100)
        args += QStringLiteral(":colorspace=%1:range=%2").arg(int(in->colorspace)).arg(int(in->color_range));
#endif
        QByteArray chain;
        if (mode == 2) {
            chain = "bwdif=mode=send_frame:parity=auto:deint=all";
        } else if (mode == 1) {
            chain = "bwdif=mode=send_frame:parity=auto:deint=interlaced";
        }
        if (withUser) {
            chain += (chain.isEmpty() ? "" : ",") + userChain;
        }
        AVFilterInOut* outputs = avfilter_inout_alloc();
        AVFilterInOut* inputs = avfilter_inout_alloc();
        bool ok = false;
        do {
            if (avfilter_graph_create_filter(&graphSrc, avfilter_get_by_name("buffer"), "in",
                                             args.toLatin1().constData(), nullptr, graph) < 0
                    || avfilter_graph_create_filter(&graphSink, avfilter_get_by_name("buffersink"), "out",
                                                    nullptr, nullptr, graph) < 0) {
                break;
            }
            outputs->name = av_strdup("in");
            outputs->filter_ctx = graphSrc;
            outputs->pad_idx = 0;
            outputs->next = nullptr;
            inputs->name = av_strdup("out");
            inputs->filter_ctx = graphSink;
            inputs->pad_idx = 0;
            inputs->next = nullptr;
            if (avfilter_graph_parse_ptr(graph, chain.constData(), &inputs, &outputs, nullptr) < 0
                    || avfilter_graph_config(graph, nullptr) < 0) {
                break;
            }
            ok = true;
        } while (false);
        avfilter_inout_free(&inputs);
        avfilter_inout_free(&outputs);
        if (!ok) {
            freeGraph();
        }
        graphWidth = in->width;
        graphHeight = in->height;
        graphFormat = in->format;
        graphMode = mode;
        graphSar = in->sample_aspect_ratio;
        graphUser = withUser;
        graphUserGeneration = userGeneration;
        return ok;
    };

    const auto drainGraph = [&](double duration) {
        while (graphSink && av_buffersink_get_frame(graphSink, filtered) >= 0) {
            AVFrame* out = av_frame_alloc();
            av_frame_move_ref(out, filtered);
            // Filters may change the time base and the frame rate.
            const double outTimeBase = av_q2d(av_buffersink_get_time_base(graphSink));
            deliver(out, out->pts * outTimeBase, out->duration > 0 ? out->duration * outTimeBase : duration);
        }
    };

    PacketQueue::Item item;
    while (m_videoPackets.get(item)) {
        if (item.serial != m_serial.load()) {
            av_packet_free(&item.pkt);
            continue;
        }
        if (item.serial != serial) {
            avcodec_flush_buffers(m_videoCtx);
            freeGraph();
            av_frame_free(&previousFrame);
            deinterlacing = false;
            serial = item.serial;
            nextPts = std::numeric_limits<double>::quiet_NaN();
            lateDrops = 0;
        }
        avcodec_send_packet(m_videoCtx, item.pkt);
        av_packet_free(&item.pkt);

        for (;;) {
            const int ret = avcodec_receive_frame(m_videoCtx, frame);
            if (ret == AVERROR_EOF) {
                if (graphSrc) {
                    if (av_buffersrc_add_frame(graphSrc, nullptr) >= 0) {
                        drainGraph(defaultDuration);
                    }
                    freeGraph();
                }
                m_videoDoneSerial.store(serial);
                avcodec_flush_buffers(m_videoCtx);
                break;
            }
            if (ret < 0) {
                break;
            }

            double pts;
            if (frame->best_effort_timestamp != AV_NOPTS_VALUE) {
                pts = frame->best_effort_timestamp * timeBase;
            } else {
                pts = std::isnan(nextPts) ? m_startTime : nextPts;
            }
            const double duration = frame->duration > 0 ? frame->duration * timeBase : defaultDuration;
            nextPts = pts + duration;
            m_decodedFrames++;

            if (!m_videoIsStill) {
                // Accurate seeking: skip everything before the target.
                if (pts + duration <= seekTargetFor(serial)) {
                    av_frame_unref(frame);
                    continue;
                }
                // Hopelessly late frames are not worth converting, but show
                // one now and then so that the picture does not freeze.
                if (m_clock.running() && pts + duration < m_clock.get() - 0.15 && lateDrops < 8) {
                    lateDrops++;
                    m_droppedFrames++;
                    av_frame_unref(frame);
                    continue;
                }
                lateDrops = 0;
            }

            AVFrame* out = av_frame_alloc();
            if (m_hwPixFmt != AV_PIX_FMT_NONE && frame->format == m_hwPixFmt) {
                if (av_hwframe_transfer_data(out, frame, 0) < 0) {
                    av_frame_free(&out);
                    av_frame_unref(frame);
                    continue;
                }
                av_frame_copy_props(out, frame);
                m_hwActive.store(true);
            } else {
                av_frame_move_ref(out, frame);
            }
            av_frame_unref(frame);
            out->sample_aspect_ratio = av_guess_sample_aspect_ratio(m_fmt, m_videoStream, out);

            const int filterGeneration = m_videoFilterGeneration.load();
            if (filterGeneration != userGeneration) {
                std::lock_guard<std::mutex> lock(m_filterMutex);
                userChain = m_videoFilters.toUtf8();
                userGeneration = filterGeneration;
                userFailed = false;
            }
            bool useUser = !userChain.isEmpty() && !userFailed && !m_videoIsStill;

            // Deinterlacing: in automatic mode the filter is only inserted
            // once an interlaced frame shows up.
            const int mode = m_videoIsStill ? 0 : m_deinterlace.load();
            if (mode == 0) {
                deinterlacing = false;
            } else if (mode == 2 || (out->flags & AV_FRAME_FLAG_INTERLACED)) {
                deinterlacing = true;
            }
            if (!deinterlacing && !useUser) {
                if (graph) {
                    freeGraph();
                }
                deliver(out, pts, duration);
                continue;
            }
            const int graphModeWanted = deinterlacing ? mode : 0;
            if (!graph || graphWidth != out->width || graphHeight != out->height
                    || graphFormat != out->format || graphMode != graphModeWanted
                    || graphUser != useUser || graphUserGeneration != userGeneration
                    || av_cmp_q(graphSar, out->sample_aspect_ratio) != 0) {
                bool built = buildGraph(out, graphModeWanted, useUser);
                if (!built && useUser) {
                    // Carry on without the user's filters.
                    userFailed = true;
                    useUser = false;
                    emit filterError(tr("Video filters: %1").arg(lastLogError()));
                    built = deinterlacing && buildGraph(out, graphModeWanted, false);
                } else if (!built) {
                    deinterlacing = false;
                }
                if (!built) {
                    deliver(out, pts, duration);
                    continue;
                }
            }
            out->pts = int64_t(std::llround(pts * 1e6));
            const int added = av_buffersrc_add_frame(graphSrc, out);
            av_frame_free(&out);
            if (added >= 0) {
                if (deinterlacing) {
                    m_deinterlaceActive.store(true);
                }
                drainGraph(duration);
            }
        }
    }

    freeGraph();
    av_frame_free(&previousFrame);
    av_frame_free(&frame);
    av_frame_free(&filtered);
}

// ---------------------------------------------------------------------------
// Audio decoder thread
// ---------------------------------------------------------------------------

void PlayerCore::freeAudioFilter()
{
    if (m_filterGraph) {
        avfilter_graph_free(&m_filterGraph);
    }
    m_filterSrc = nullptr;
    m_filterSink = nullptr;
}

// Builds "abuffer -> [atempo] -> [user filters] -> ... -> aformat ->
// abuffersink": tempo change without pitch shift, the optional processing
// and the conversion to the device format.
bool PlayerCore::configureAudioFilter(const AVFrame* frame, const AudioOutput::Format& format, double speed)
{
    QString userChain;
    {
        std::lock_guard<std::mutex> lock(m_filterMutex);
        userChain = m_audioFilters;
        // Custom downmix: a "pan" filter over the channels this stream has.
        if (m_mappingEnabled && format.channels == 2 && frame->ch_layout.order == AV_CHANNEL_ORDER_NATIVE) {
            QStringList sides[2];
            QString first;
            for (int i = 0; i < frame->ch_layout.nb_channels; i++) {
                char name[16] = {};
                av_channel_name(name, sizeof(name), av_channel_layout_channel_from_index(&frame->ch_layout, unsigned(i)));
                const QString channel = QString::fromLatin1(name);
                if (first.isEmpty()) {
                    first = channel;
                }
                if (m_mappingLeft.contains(channel)) {
                    sides[0] << channel;
                }
                if (m_mappingRight.contains(channel)) {
                    sides[1] << channel;
                }
            }
            // "pan" does not accept named and numbered channels together.
            const auto side = [&sides, &first](int index) {
                const QString output = index == 0 ? QStringLiteral("FL") : QStringLiteral("FR");
                return sides[index].isEmpty() ? QStringLiteral("%1=0*%2").arg(output, first)
                       : QStringLiteral("%1<%2").arg(output, sides[index].join(QLatin1Char('+')));
            };
            const QString pan = QStringLiteral("pan=stereo|%1|%2").arg(side(0), side(1));
            userChain = userChain.isEmpty() ? pan : pan + QLatin1Char(',') + userChain;
        }
    }
    if (!userChain.isEmpty()) {
        if (buildAudioFilter(frame, format, speed, userChain)) {
            return true;
        }
        // Report a broken chain once and carry on without it.
        const int generation = m_audioFilterGeneration.load();
        if (m_audioFilterErrorGeneration != generation) {
            m_audioFilterErrorGeneration = generation;
            emit filterError(tr("Audio filters: %1").arg(lastLogError()));
        }
    }
    return buildAudioFilter(frame, format, speed, QString());
}

bool PlayerCore::buildAudioFilter(const AVFrame* frame, const AudioOutput::Format& format, double speed,
                                  const QString& userChain)
{
    freeAudioFilter();
    t_lastLogError.clear();
    m_filterGraph = avfilter_graph_alloc();
    if (!m_filterGraph) {
        return false;
    }

    AVChannelLayout layout = {};
    if (frame->ch_layout.order == AV_CHANNEL_ORDER_UNSPEC || av_channel_layout_check(&frame->ch_layout) == 0) {
        av_channel_layout_default(&layout, frame->ch_layout.nb_channels);
    } else {
        av_channel_layout_copy(&layout, &frame->ch_layout);
    }
    char layoutName[128] = {};
    av_channel_layout_describe(&layout, layoutName, sizeof(layoutName));
    av_channel_layout_uninit(&layout);

    const QString sourceArgs = QStringLiteral("time_base=1/%1:sample_rate=%1:sample_fmt=%2:channel_layout=%3")
                               .arg(frame->sample_rate)
                               .arg(QString::fromLatin1(av_get_sample_fmt_name(AVSampleFormat(frame->format))),
                                    QString::fromLatin1(layoutName));

    QStringList chain;
    const QString tempo = tempoFilters(speed);
    if (!tempo.isEmpty()) {
        chain << tempo;
    }
    if (!userChain.isEmpty()) {
        chain << userChain;
    }
    if (m_audioNormalize.load()) {
        chain << QStringLiteral("dynaudnorm=f=250:g=15");
    }
    const double boost = m_audioBoost.load();
    if (boost > 1.001) {
        chain << QStringLiteral("volume=%1").arg(boost, 0, 'f', 3) << QStringLiteral("alimiter=limit=0.98:level=disabled");
    }
    chain << QStringLiteral("aformat=sample_fmts=%1:sample_rates=%2:channel_layouts=%3")
          .arg(format.isFloat ? QStringLiteral("flt") : QStringLiteral("s16"))
          .arg(format.sampleRate)
          .arg(QString::fromLatin1(format.layout));

    bool ok = false;
    AVFilterInOut* outputs = avfilter_inout_alloc();
    AVFilterInOut* inputs = avfilter_inout_alloc();
    do {
        if (avfilter_graph_create_filter(&m_filterSrc, avfilter_get_by_name("abuffer"), "in",
                                         sourceArgs.toLatin1().constData(), nullptr, m_filterGraph) < 0) {
            break;
        }
        if (avfilter_graph_create_filter(&m_filterSink, avfilter_get_by_name("abuffersink"), "out",
                                         nullptr, nullptr, m_filterGraph) < 0) {
            break;
        }
        outputs->name = av_strdup("in");
        outputs->filter_ctx = m_filterSrc;
        outputs->pad_idx = 0;
        outputs->next = nullptr;
        inputs->name = av_strdup("out");
        inputs->filter_ctx = m_filterSink;
        inputs->pad_idx = 0;
        inputs->next = nullptr;
        if (avfilter_graph_parse_ptr(m_filterGraph, chain.join(QLatin1Char(',')).toUtf8().constData(),
                                     &inputs, &outputs, nullptr) < 0) {
            break;
        }
        if (avfilter_graph_config(m_filterGraph, nullptr) < 0) {
            break;
        }
        ok = true;
    } while (false);
    avfilter_inout_free(&inputs);
    avfilter_inout_free(&outputs);

    if (!ok) {
        freeAudioFilter();
    }
    return ok;
}

void PlayerCore::audioLoop()
{
    AVFrame* frame = av_frame_alloc();
    AVFrame* filtered = av_frame_alloc();
    const double timeBase = av_q2d(m_audioStream->time_base);
    int serial = -1;
    double nextPts = std::numeric_limits<double>::quiet_NaN();

    // Parameters the current filter graph was built for
    int graphFormat = -1;
    int graphRate = 0;
    int graphGeneration = -1;
    int graphSettings = -1;
    double graphSpeed = 0.0;
    AVChannelLayout graphLayout = {};
    double basePts = 0.0;
    int64_t outSamples = 0;

    PacketQueue::Item item;
    while (m_audioPackets.get(item)) {
        if (item.serial != m_serial.load()) {
            av_packet_free(&item.pkt);
            continue;
        }
        if (item.serial != serial) {
            avcodec_flush_buffers(m_audioCtx);
            freeAudioFilter();
            serial = item.serial;
            nextPts = std::numeric_limits<double>::quiet_NaN();
        }
        avcodec_send_packet(m_audioCtx, item.pkt);
        av_packet_free(&item.pkt);

        for (;;) {
            const int ret = avcodec_receive_frame(m_audioCtx, frame);
            if (ret == AVERROR_EOF) {
                m_audioDoneSerial.store(serial);
                avcodec_flush_buffers(m_audioCtx);
                break;
            }
            if (ret < 0) {
                break;
            }
            if (frame->sample_rate <= 0 || frame->nb_samples <= 0) {
                av_frame_unref(frame);
                continue;
            }

            double pts;
            if (frame->pts != AV_NOPTS_VALUE) {
                pts = frame->pts * timeBase;
            } else {
                pts = std::isnan(nextPts) ? m_clock.get() : nextPts;
            }
            const double duration = double(frame->nb_samples) / frame->sample_rate;
            nextPts = pts + duration;

            if (pts + duration <= seekTargetFor(serial)) {
                av_frame_unref(frame);
                continue;
            }

            AudioOutput::Format format = m_audio.format();
            while (!format.valid() && !m_abort.load() && serial == m_serial.load()) {
                // The output device is being reopened.
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
                format = m_audio.format();
            }
            if (!format.valid()) {
                av_frame_unref(frame);
                continue;
            }

            const double speed = m_speed.load();
            const int settings = m_audioFilterGeneration.load();
            if (!m_filterGraph || graphFormat != frame->format || graphRate != frame->sample_rate
                    || graphGeneration != format.generation || graphSpeed != speed || graphSettings != settings
                    || av_channel_layout_compare(&graphLayout, &frame->ch_layout) != 0) {
                if (!configureAudioFilter(frame, format, speed)) {
                    av_frame_unref(frame);
                    continue;
                }
                graphFormat = frame->format;
                graphRate = frame->sample_rate;
                graphGeneration = format.generation;
                graphSettings = settings;
                graphSpeed = speed;
                av_channel_layout_uninit(&graphLayout);
                av_channel_layout_copy(&graphLayout, &frame->ch_layout);
                basePts = pts;
                outSamples = 0;
            }

            if (av_buffersrc_add_frame(m_filterSrc, frame) < 0) {
                av_frame_unref(frame);
                continue;
            }
            while (av_buffersink_get_frame(m_filterSink, filtered) >= 0) {
                const double mediaPts = basePts + double(outSamples) / format.sampleRate * speed;
                outSamples += filtered->nb_samples;
                m_audio.write(filtered->data[0], filtered->nb_samples * format.bytesPerFrame(), mediaPts, speed, serial);
                av_frame_unref(filtered);
            }
        }
    }

    av_channel_layout_uninit(&graphLayout);
    av_frame_free(&frame);
    av_frame_free(&filtered);
}
