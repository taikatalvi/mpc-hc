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

#include "Subtitles.h"

#include <QFile>
#include <QFileInfo>
#include <QPainter>
#include <QStringDecoder>

#include <algorithm>
#include <cstring>

extern "C" {
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/dict.h>
}

namespace
{
    constexpr qint64 kDefaultDurationMs = 5000;
    constexpr size_t kMaxBitmapEvents = 64;

    void assMessage(int, const char*, va_list, void*)
    {
        // libass is rather chatty; ignore its diagnostics.
    }

    bool isValidUtf8(const QByteArray& data)
    {
        QStringDecoder decoder(QStringDecoder::Utf8);
        const QString text = decoder.decode(data);
        Q_UNUSED(text);
        return !decoder.hasError();
    }

    // Picks the code page for a subtitle file that is not UTF-8. Text written
    // in a non-Latin alphabet consists almost entirely of bytes >= 0xC0, while
    // Latin text only has an occasional accented letter. If the text looks
    // non-Latin but the configured fallback is a Latin code page, assume
    // Cyrillic (CP1251), by far the most common such case.
    QByteArray guessEncoding(const QByteArray& data, const QByteArray& fallback)
    {
        qint64 letters = 0;
        qint64 high = 0;
        for (const char c : data) {
            const uchar byte = uchar(c);
            if (byte >= 0xC0) {
                high++;
                letters++;
            } else if ((byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z')) {
                letters++;
            }
        }
        static const QList<QByteArray> latin = {
            "CP1250", "CP1252", "CP1254", "CP1257", "ISO-8859-1", "ISO-8859-2", "ISO-8859-15", "LATIN1"
        };
        if (letters > 0 && high * 2 > letters && latin.contains(fallback.toUpper())) {
            return QByteArrayLiteral("CP1251");
        }
        return fallback;
    }
}

Subtitles::Subtitles() = default;

Subtitles::~Subtitles()
{
    reset();
}

void Subtitles::reset()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    for (Track& track : m_tracks) {
        if (track.ass) {
            ass_free_track(track.ass);
        }
    }
    m_tracks.clear();
    if (m_renderer) {
        ass_renderer_done(m_renderer);
        m_renderer = nullptr;
    }
    if (m_library) {
        ass_library_done(m_library);
        m_library = nullptr;
    }
    m_selected = -1;
    m_forceRedraw = true;
    m_lastBitmapIds.clear();
    m_revision++;
}

void Subtitles::ensureLibrary()
{
    if (!m_library) {
        m_library = ass_library_init();
        ass_set_message_cb(m_library, assMessage, nullptr);
        ass_set_extract_fonts(m_library, 1);
    }
}

void Subtitles::ensureRenderer()
{
    ensureLibrary();
    if (!m_renderer) {
        m_renderer = ass_renderer_init(m_library);
        ass_set_fonts(m_renderer, nullptr, "sans-serif", ASS_FONTPROVIDER_AUTODETECT, nullptr, 1);
        ass_set_font_scale(m_renderer, m_fontScale);
        ass_set_line_position(m_renderer, 100.0 - m_position);
    }
}

void Subtitles::addFont(const QByteArray& name, const QByteArray& data)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    ensureLibrary();
    ass_add_font(m_library, const_cast<char*>(name.constData()), const_cast<char*>(data.constData()), int(data.size()));
}

void Subtitles::setPlainTextStyle(const QByteArray& header)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_plainTextStyle = header;
}

int Subtitles::addTextTrack(const QByteArray& assHeader, bool styled)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    ensureRenderer();
    Track track;
    track.ass = ass_new_track(m_library);
    track.header = (!styled && !m_plainTextStyle.isEmpty()) ? m_plainTextStyle : assHeader;
    if (!track.header.isEmpty()) {
        ass_process_codec_private(track.ass, const_cast<char*>(track.header.constData()), int(track.header.size()));
    }
    m_tracks.push_back(std::move(track));
    return int(m_tracks.size()) - 1;
}

int Subtitles::addBitmapTrack(QSize codedSize)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    Track track;
    track.codedSize = codedSize;
    m_tracks.push_back(std::move(track));
    return int(m_tracks.size()) - 1;
}

int Subtitles::loadExternal(const QString& path, const QByteArray& fallbackEncoding, QString* title)
{
    AVFormatContext* fmt = nullptr;
    if (avformat_open_input(&fmt, path.toUtf8().constData(), nullptr, nullptr) < 0) {
        return -1;
    }
    int result = -1;
    AVCodecContext* ctx = nullptr;
    AVPacket* pkt = av_packet_alloc();

    do {
        if (avformat_find_stream_info(fmt, nullptr) < 0) {
            break;
        }
        const int streamIndex = av_find_best_stream(fmt, AVMEDIA_TYPE_SUBTITLE, -1, -1, nullptr, 0);
        if (streamIndex < 0) {
            break;
        }
        AVStream* stream = fmt->streams[streamIndex];
        const AVCodec* codec = avcodec_find_decoder(stream->codecpar->codec_id);
        if (!codec) {
            break;
        }
        ctx = avcodec_alloc_context3(codec);
        avcodec_parameters_to_context(ctx, stream->codecpar);
        ctx->pkt_timebase = stream->time_base;

        const AVCodecDescriptor* desc = avcodec_descriptor_get(codec->id);
        const bool isText = desc && (desc->props & AV_CODEC_PROP_TEXT_SUB);

        AVDictionary* options = nullptr;
        if (isText && !fallbackEncoding.isEmpty()) {
            // Legacy subtitle files are frequently stored in a local code
            // page; recode them if they are not valid UTF-8.
            QFile file(path);
            if (file.open(QIODevice::ReadOnly)) {
                const QByteArray data = file.read(4 << 20);
                const bool utf16 = data.startsWith("\xff\xfe") || data.startsWith("\xfe\xff");
                if (!utf16 && !isValidUtf8(data)) {
                    av_dict_set(&options, "sub_charenc", guessEncoding(data, fallbackEncoding).constData(), 0);
                }
            }
        }
        const int openResult = avcodec_open2(ctx, codec, &options);
        av_dict_free(&options);
        if (openResult < 0) {
            break;
        }

        int track;
        if (isText) {
            track = addTextTrack(QByteArray(reinterpret_cast<const char*>(ctx->subtitle_header), ctx->subtitle_header_size),
                                 codec->id == AV_CODEC_ID_ASS || codec->id == AV_CODEC_ID_SSA);
        } else {
            track = addBitmapTrack(QSize(ctx->width, ctx->height));
        }

        while (av_read_frame(fmt, pkt) >= 0) {
            if (pkt->stream_index == streamIndex) {
                AVSubtitle sub;
                int got = 0;
                if (avcodec_decode_subtitle2(ctx, &sub, &got, pkt) >= 0 && got) {
                    const qint64 ptsMs = sub.pts != AV_NOPTS_VALUE
                                         ? sub.pts / 1000
                                         : av_rescale_q(pkt->pts, stream->time_base, { 1, 1000 });
                    const qint64 durationMs = av_rescale_q(pkt->duration, stream->time_base, { 1, 1000 });
                    process(track, sub, ptsMs, durationMs);
                    avsubtitle_free(&sub);
                }
            }
            av_packet_unref(pkt);
        }
        if (title) {
            *title = QFileInfo(path).fileName();
        }
        result = track;
    } while (false);

    av_packet_free(&pkt);
    avcodec_free_context(&ctx);
    avformat_close_input(&fmt);
    return result;
}

void Subtitles::process(int trackIndex, const AVSubtitle& sub, qint64 ptsMs, qint64 durationMs)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (trackIndex < 0 || trackIndex >= int(m_tracks.size())) {
        return;
    }
    Track& track = m_tracks[size_t(trackIndex)];

    const qint64 start = ptsMs + sub.start_display_time;
    qint64 duration = -1;
    if (sub.end_display_time != 0 && sub.end_display_time != UINT32_MAX) {
        duration = qint64(sub.end_display_time) - qint64(sub.start_display_time);
    } else if (durationMs > 0) {
        duration = durationMs;
    }

    if (track.ass) {
        for (unsigned i = 0; i < sub.num_rects; i++) {
            const AVSubtitleRect* rect = sub.rects[i];
            if (rect->type != SUBTITLE_ASS || !rect->ass) {
                continue;
            }
            // The line starts with a "ReadOrder" field that libass uses to
            // drop duplicates. Decoders restart that counter after a seek,
            // so identify events by content and number them ourselves.
            const char* comma = std::strchr(rect->ass, ',');
            if (!comma) {
                continue;
            }
            const qint64 length = duration > 0 ? duration : kDefaultDurationMs;
            const QByteArray body(comma);
            const QByteArray key = QByteArray::number(start) + ':' + QByteArray::number(length) + body;
            if (track.seenEvents.contains(key)) {
                continue;
            }
            track.seenEvents.insert(key);
            Track::TextEvent textEvent;
            textEvent.id = track.nextReadOrder;
            textEvent.start = start;
            textEvent.duration = length;
            textEvent.body = body;
            track.textEvents.push_back(std::move(textEvent));
            m_revision++;
            const QByteArray line = QByteArray::number(track.nextReadOrder++) + body;
            // Older libass versions take a non-const pointer here.
            ass_process_chunk(track.ass, const_cast<char*>(line.constData()), int(line.size()), start, length);
            m_forceRedraw = true;
        }
        return;
    }

    // Bitmap subtitle. A new event terminates open-ended predecessors; an
    // event without rectangles only clears the screen.
    for (BitmapEvent& event : track.events) {
        if (event.end < 0 && event.start <= start) {
            event.end = start;
        }
    }

    BitmapEvent event;
    event.start = start;
    event.end = duration > 0 ? start + duration : -1;
    event.id = m_nextEventId++;
    for (unsigned i = 0; i < sub.num_rects; i++) {
        const AVSubtitleRect* rect = sub.rects[i];
        if (rect->type != SUBTITLE_BITMAP || !rect->data[0] || !rect->data[1] || rect->w <= 0 || rect->h <= 0) {
            continue;
        }
        QImage indexed(rect->w, rect->h, QImage::Format_Indexed8);
        QList<QRgb> palette(256);
        std::memcpy(palette.data(), rect->data[1], size_t(std::min(rect->nb_colors, 256)) * 4);
        indexed.setColorTable(palette);
        for (int y = 0; y < rect->h; y++) {
            std::memcpy(indexed.scanLine(y), rect->data[0] + y * rect->linesize[0], size_t(rect->w));
        }
        BitmapRect out;
        out.image = indexed.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        out.rect = QRect(rect->x, rect->y, rect->w, rect->h);
        event.rects.push_back(std::move(out));
    }
    if (!event.rects.isEmpty()) {
        track.events.push_back(std::move(event));
        if (track.events.size() > kMaxBitmapEvents) {
            track.events.erase(track.events.begin());
        }
    }
}

void Subtitles::flushBitmaps()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    for (Track& track : m_tracks) {
        track.events.clear();
    }
    m_forceRedraw = true;
}

namespace
{
    // Splits off the first n comma separated fields of an event body.
    QByteArray fieldsAfter(const QByteArray& body, int commas)
    {
        qsizetype pos = -1;
        for (int i = 0; i < commas; i++) {
            pos = body.indexOf(',', pos + 1);
            if (pos < 0) {
                return QByteArray();
            }
        }
        return body.mid(pos + 1);
    }

    QString plainText(const QByteArray& body)
    {
        QString text = QString::fromUtf8(fieldsAfter(body, 8));
        QString result;
        bool inTag = false;
        for (qsizetype i = 0; i < text.size(); i++) {
            const QChar c = text[i];
            if (c == QLatin1Char('{')) {
                inTag = true;
            } else if (c == QLatin1Char('}') && inTag) {
                inTag = false;
            } else if (!inTag) {
                if (c == QLatin1Char('\\') && i + 1 < text.size()) {
                    const QChar next = text[i + 1];
                    if (next == QLatin1Char('N') || next == QLatin1Char('n')) {
                        result += QLatin1Char('\n');
                        i++;
                        continue;
                    }
                    if (next == QLatin1Char('h')) {
                        result += QLatin1Char(' ');
                        i++;
                        continue;
                    }
                }
                result += c;
            }
        }
        return result.trimmed();
    }

    QString formatTime(qint64 ms, bool srt)
    {
        ms = std::max<qint64>(ms, 0);
        const qint64 h = ms / 3600000, m = (ms / 60000) % 60, s = (ms / 1000) % 60;
        if (srt) {
            return QStringLiteral("%1:%2:%3,%4").arg(h, 2, 10, QLatin1Char('0')).arg(m, 2, 10, QLatin1Char('0'))
                   .arg(s, 2, 10, QLatin1Char('0')).arg(ms % 1000, 3, 10, QLatin1Char('0'));
        }
        return QStringLiteral("%1:%2:%3.%4").arg(h).arg(m, 2, 10, QLatin1Char('0'))
               .arg(s, 2, 10, QLatin1Char('0')).arg((ms % 1000) / 10, 2, 10, QLatin1Char('0'));
    }
}

bool Subtitles::isTextTrack(int track) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return track >= 0 && track < int(m_tracks.size()) && m_tracks[size_t(track)].ass != nullptr;
}

QVector<Subtitles::EventInfo> Subtitles::events(int track) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    QVector<EventInfo> result;
    if (track < 0 || track >= int(m_tracks.size())) {
        return result;
    }
    for (const Track::TextEvent& event : m_tracks[size_t(track)].textEvents) {
        result.push_back({ event.id, event.start, event.duration, plainText(event.body) });
    }
    std::stable_sort(result.begin(), result.end(), [](const EventInfo & a, const EventInfo & b) {
        return a.start < b.start;
    });
    return result;
}

bool Subtitles::setEventTiming(int trackIndex, int id, qint64 start, qint64 duration, bool shiftFollowing)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (trackIndex < 0 || trackIndex >= int(m_tracks.size())) {
        return false;
    }
    Track& track = m_tracks[size_t(trackIndex)];
    if (!track.ass) {
        return false;
    }
    qint64 oldStart = 0;
    bool found = false;
    for (const Track::TextEvent& event : track.textEvents) {
        if (event.id == id) {
            oldStart = event.start;
            found = true;
        }
    }
    if (!found) {
        return false;
    }
    const qint64 delta = start - oldStart;
    for (Track::TextEvent& event : track.textEvents) {
        if (event.id == id) {
            event.start = start;
            event.duration = std::max<qint64>(duration, 1);
        } else if (shiftFollowing && event.start >= oldStart) {
            event.start += delta;
        } else {
            continue;
        }
        for (int i = 0; i < track.ass->n_events; i++) {
            if (track.ass->events[i].ReadOrder == event.id) {
                track.ass->events[i].Start = event.start;
                track.ass->events[i].Duration = event.duration;
            }
        }
    }
    m_revision++;
    m_forceRedraw = true;
    return true;
}

bool Subtitles::save(int trackIndex, const QString& path) const
{
    const QVector<EventInfo> sorted = events(trackIndex);
    std::lock_guard<std::mutex> lock(m_mutex);
    if (trackIndex < 0 || trackIndex >= int(m_tracks.size()) || !m_tracks[size_t(trackIndex)].ass) {
        return false;
    }
    const Track& track = m_tracks[size_t(trackIndex)];
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }

    if (QFileInfo(path).suffix().compare(QLatin1String("srt"), Qt::CaseInsensitive) == 0) {
        int number = 1;
        for (const EventInfo& event : sorted) {
            if (event.text.isEmpty()) {
                continue;
            }
            const QString block = QStringLiteral("%1\n%2 --> %3\n%4\n\n")
                                  .arg(number++)
                                  .arg(formatTime(event.start, true), formatTime(event.start + event.duration, true), event.text);
            file.write(block.toUtf8());
        }
        return true;
    }

    QByteArray header = track.header;
    if (header.isEmpty()) {
        header = "[Script Info]\nScriptType: v4.00+\n";
    }
    if (!header.contains("[Events]")) {
        if (!header.endsWith('\n')) {
            header += '\n';
        }
        header += "\n[Events]\nFormat: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n";
    } else if (!header.endsWith('\n')) {
        header += '\n';
    }
    file.write(header);
    for (const EventInfo& info : sorted) {
        for (const Track::TextEvent& event : track.textEvents) {
            if (event.id != info.id) {
                continue;
            }
            // body: ",Layer,Style,..." -> "Dialogue: Layer,Start,End,Style,..."
            const QByteArray fields = event.body.mid(1);
            const qsizetype comma = fields.indexOf(',');
            if (comma < 0) {
                continue;
            }
            file.write("Dialogue: " + fields.left(comma) + ',' + formatTime(event.start, false).toLatin1() + ','
                       + formatTime(event.start + event.duration, false).toLatin1() + fields.mid(comma) + '\n');
        }
    }
    return true;
}

quint64 Subtitles::revision() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_revision;
}

void Subtitles::select(int track)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (track < -1 || track >= int(m_tracks.size())) {
        track = -1;
    }
    if (track != m_selected) {
        m_selected = track;
        m_forceRedraw = true;
    }
}

int Subtitles::selected() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_selected;
}

int Subtitles::trackCount() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return int(m_tracks.size());
}

void Subtitles::setFontScale(double scale)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_fontScale = scale;
    if (m_renderer) {
        ass_set_font_scale(m_renderer, scale);
    }
    m_forceRedraw = true;
}

void Subtitles::setPosition(int percent)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_position = std::clamp(percent, 0, 100);
    if (m_renderer) {
        ass_set_line_position(m_renderer, 100.0 - m_position);
    }
    m_forceRedraw = true;
}

// Blends one libass glyph bitmap into the premultiplied RGBA overlay.
void Subtitles::blend(const ASS_Image* img)
{
    const unsigned r = (img->color >> 24) & 0xff;
    const unsigned g = (img->color >> 16) & 0xff;
    const unsigned b = (img->color >> 8) & 0xff;
    const unsigned opacity = 255 - (img->color & 0xff);

    const int x0 = std::max(0, img->dst_x);
    const int y0 = std::max(0, img->dst_y);
    const int x1 = std::min(m_image.width(), img->dst_x + img->w);
    const int y1 = std::min(m_image.height(), img->dst_y + img->h);

    for (int y = y0; y < y1; y++) {
        const unsigned char* src = img->bitmap + (y - img->dst_y) * img->stride + (x0 - img->dst_x);
        uchar* dst = m_image.scanLine(y) + x0 * 4;
        for (int x = x0; x < x1; x++, src++, dst += 4) {
            const unsigned a = (*src * opacity + 127) / 255;
            if (a == 0) {
                continue;
            }
            const unsigned inv = 255 - a;
            dst[0] = uchar((r * a + dst[0] * inv + 127) / 255);
            dst[1] = uchar((g * a + dst[1] * inv + 127) / 255);
            dst[2] = uchar((b * a + dst[2] * inv + 127) / 255);
            dst[3] = uchar(a + (dst[3] * inv + 127) / 255);
        }
    }
}

bool Subtitles::render(double timeSec, QSize frameSize, QSize videoSize, QImage& image)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (frameSize != m_lastFrameSize) {
        m_lastFrameSize = frameSize;
        m_forceRedraw = true;
    }

    auto setEmpty = [&]() {
        const bool changed = !m_lastEmpty || m_forceRedraw;
        m_lastEmpty = true;
        m_forceRedraw = false;
        m_lastBitmapIds.clear();
        if (changed) {
            image = QImage();
        }
        return changed;
    };

    if (m_selected < 0 || m_selected >= int(m_tracks.size()) || frameSize.isEmpty() || videoSize.isEmpty()) {
        return setEmpty();
    }

    Track& track = m_tracks[size_t(m_selected)];
    const qint64 timeMs = qint64(timeSec * 1000.0);

    if (track.ass) {
        ass_set_frame_size(m_renderer, frameSize.width(), frameSize.height());
        ass_set_storage_size(m_renderer, videoSize.width(), videoSize.height());
        int detectChange = 0;
        const ASS_Image* img = ass_render_frame(m_renderer, track.ass, timeMs, &detectChange);
        if (!img) {
            return setEmpty();
        }
        if (!detectChange && !m_forceRedraw && !m_lastEmpty) {
            return false;
        }
        if (m_image.size() != frameSize || m_image.format() != QImage::Format_RGBA8888_Premultiplied) {
            m_image = QImage(frameSize, QImage::Format_RGBA8888_Premultiplied);
        }
        m_image.fill(Qt::transparent);
        for (; img; img = img->next) {
            if (img->w > 0 && img->h > 0) {
                blend(img);
            }
        }
        m_lastEmpty = false;
        m_forceRedraw = false;
        image = m_image;
        return true;
    }

    // Bitmap track
    QVector<quint64> ids;
    QVector<const BitmapEvent*> active;
    for (const BitmapEvent& event : track.events) {
        if (event.start <= timeMs && (event.end < 0 || timeMs < event.end)) {
            ids.push_back(event.id);
            active.push_back(&event);
        }
    }
    if (active.isEmpty()) {
        return setEmpty();
    }
    if (ids == m_lastBitmapIds && !m_forceRedraw && !m_lastEmpty) {
        return false;
    }

    m_image = QImage(frameSize, QImage::Format_RGBA8888_Premultiplied);
    m_image.fill(Qt::transparent);
    const QSize coded = track.codedSize.isEmpty() ? videoSize : track.codedSize;
    const double sx = double(frameSize.width()) / coded.width();
    const double sy = double(frameSize.height()) / coded.height();
    {
        QPainter painter(&m_image);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        for (const BitmapEvent* event : active) {
            for (const BitmapRect& rect : event->rects) {
                const QRectF target(rect.rect.x() * sx, rect.rect.y() * sy, rect.rect.width() * sx, rect.rect.height() * sy);
                painter.drawImage(target, rect.image);
            }
        }
    }
    m_lastBitmapIds = ids;
    m_lastEmpty = false;
    m_forceRedraw = false;
    image = m_image;
    return true;
}

bool Subtitles::step(double timeSec, int movement, double& target) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_selected < 0 || m_selected >= int(m_tracks.size())) {
        return false;
    }
    const Track& track = m_tracks[size_t(m_selected)];
    const qint64 nowMs = qint64(timeSec * 1000.0);

    if (track.ass) {
        const long long delta = ass_step_sub(track.ass, nowMs, movement);
        if (delta == 0) {
            return false;
        }
        target = (nowMs + delta) / 1000.0;
        return true;
    }

    qint64 best = -1;
    for (const BitmapEvent& event : track.events) {
        if (movement > 0 && event.start > nowMs + 100) {
            if (best < 0 || event.start < best) {
                best = event.start;
            }
        } else if (movement < 0 && event.start < nowMs - 1000) {
            if (event.start > best) {
                best = event.start;
            }
        }
    }
    if (best < 0) {
        return false;
    }
    target = best / 1000.0;
    return true;
}
