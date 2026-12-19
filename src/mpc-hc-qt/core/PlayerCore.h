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

#pragma once

#include "AudioOutput.h"
#include "Clock.h"
#include "Queues.h"
#include "Subtitles.h"

#include <QList>
#include <QMap>
#include <QObject>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QTimer>

#include <atomic>
#include <condition_variable>
#include <map>
#include <mutex>
#include <thread>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
}

struct AVFilterContext;
struct AVFilterGraph;

struct TrackInfo {
    int streamIndex = -1;   // index in the container, -1 for external tracks
    int subtitleTrack = -1; // index inside Subtitles (subtitle tracks only)
    QString title;
    QString language;
    QString codec;
    QString details;
    bool isDefault = false;
    bool isForced = false;
    bool isExternal = false;

    QString displayName() const;
};

struct ChapterInfo {
    double start = 0.0;
    QString title;
};

// Receiver of decoded video frames (implemented by the video widget).
class VideoSink
{
public:
    virtual ~VideoSink() = default;
    // Takes ownership of the frame. sar is the sample aspect ratio,
    // rotation is clockwise in degrees (0, 90, 180, 270).
    virtual void presentFrame(AVFrame* frame, double pts, double sar, int rotation) = 0;
    virtual void clearFrame() = 0;
};

// FFmpeg based playback engine: demuxing, decoding, A/V synchronization.
// All public methods must be called from the GUI thread.
class PlayerCore : public QObject
{
    Q_OBJECT

public:
    enum State { Closed, Opening, Playing, Paused, Stopped };
    Q_ENUM(State)

    struct OpenOptions {
        double startPosition = 0.0;
        bool hwDecoding = true;
        bool subtitlesEnabled = true;
        bool autoloadSubtitles = true;
        QStringList audioLanguages;    // preferred, in order
        QStringList subtitleLanguages; // preferred, in order
        QByteArray subtitleEncoding;   // fallback for non UTF-8 files
        QByteArray subtitleStyle;      // ASS header for plain text subtitles
        // Capture devices: name of the libavdevice input ("avfoundation",
        // "v4l2", "lavfi", ...) and its options. Empty: probe the URL.
        QByteArray inputFormat;
        QMap<QString, QString> inputOptions;
    };

    explicit PlayerCore(QObject* parent = nullptr);
    ~PlayerCore() override;

    void setVideoSink(VideoSink* sink) { m_sink = sink; }

    void open(const QString& url, const OpenOptions& options);
    void close();

    void play();
    void pause();
    void togglePlayPause();
    void stop();

    // Positions are in seconds relative to the start of the file.
    void seek(double position, bool accurate = true);
    void seekRelative(double delta, bool accurate = true);
    void stepFrame();
    void stepFrameBack();

    void setSpeed(double speed);
    double speed() const { return m_speed.load(); }

    void setVolume(double volume) { m_audio.setVolume(volume); }
    void setMuted(bool muted) { m_audio.setMuted(muted); }
    void setAudioDelay(double seconds) { m_audio.setDelay(seconds); }
    double audioDelay() const { return m_audio.delay(); }
    void setSubtitleDelay(double seconds) { m_subtitleDelay = seconds; }
    // 0: off, 1: only frames flagged as interlaced, 2: every frame
    void setDeinterlace(int mode) { m_deinterlace.store(mode); }
    void setAudioNormalize(bool enabled);
    // Linear gain applied before the output (1.0 = none).
    void setAudioBoost(double gain);
    void setMultichannelAudio(bool enabled);
    // Additional libavfilter chains inserted into the video and the audio
    // path, e.g. "hqdn3d,unsharp" or "equalizer=f=100:g=4". Empty: none.
    void setVideoFilters(const QString& chain);
    void setAudioFilters(const QString& chain);
    // Neural super resolution and frame interpolation of macOS, applied to
    // the frames that qualify (see platform/AppleFrameProcessor).
    void setAppleEnhancement(bool superResolution, bool frameInterpolation);
    // Size of the decoded frames (before aspect ratio and rotation).
    QSize codedVideoSize() const;
    // Bits per component of the video stream (0: none or unknown).
    int videoBitDepth() const;
    // Custom downmix to stereo: the input channels ("FL", "FC", "LFE", ...)
    // that are mixed into the left and into the right speaker. Only used
    // while the output device is opened in stereo.
    void setChannelMapping(bool enabled, const QStringList& left, const QStringList& right);
    // Reads every line of the embedded text subtitles in the background
    // (local files only); normally they arrive as playback gets to them.
    void loadAllSubtitles();
    // Tries to build the chain; returns the error text, empty if it is valid.
    static QString checkFilters(const QString& chain, bool video);
    double subtitleDelay() const { return m_subtitleDelay; }

    State state() const { return m_state; }
    bool isOpen() const { return m_state == Playing || m_state == Paused || m_state == Stopped; }
    QString url() const { return m_url; }
    double position() const;
    double duration() const { return m_duration; }
    bool isSeekable() const { return m_seekable; }
    bool hasVideo() const { return m_hasVideo; }
    bool hasAudio() const { return m_hasAudio; }
    QSize videoSize() const { return m_videoSize; } // display size (aspect corrected)
    double frameRate() const { return m_frameRate; }

    // The lists are filled by the demuxer thread while a file is being
    // opened, so they are only handed out once it is open.
    const QList<TrackInfo>& videoTracks() const { return isOpen() ? m_videoTracks : m_noTracks; }
    const QList<TrackInfo>& audioTracks() const { return isOpen() ? m_audioTracks : m_noTracks; }
    const QList<TrackInfo>& subtitleTracks() const { return isOpen() ? m_subtitleTracks : m_noTracks; }
    const QList<ChapterInfo>& chapters() const { return isOpen() ? m_chapters : m_noChapters; }
    int currentAudioTrack() const { return isOpen() ? m_currentAudio : -1; }
    int currentSubtitleTrack() const { return isOpen() ? m_currentSubtitle : -1; }
    void selectAudioTrack(int index);
    void selectSubtitleTrack(int index); // -1 disables subtitles
    bool loadSubtitleFile(const QString& path);

    QString mediaInfo() const { return m_mediaInfo; }
    // Container tags with lower-case keys (title, artist, album, ...).
    QMap<QString, QString> metadata() const { return isOpen() ? m_metadata : QMap<QString, QString>(); }
    QString statistics() const;
    QString videoDecoderName() const { return m_videoDecoderName; }
    // Name of the hardware decoder in use, empty for software decoding.
    QString hwDecoderName() const { return m_hwActive.load() ? m_hwName : QString(); }

    Subtitles* subtitles() { return &m_subtitles; }
    // Renders subtitles for the frame with the given timestamp.
    bool renderSubtitles(double framePts, QSize frameSize, QSize storageSize, QImage& image);
    bool stepSubtitle(int movement);
    // Offset between subtitle timestamps of the selected track and file
    // positions (non-zero for embedded tracks of files not starting at 0).
    double subtitleTimeOffset() const;

signals:
    void stateChanged(PlayerCore::State state);
    void mediaOpened();
    void openFailed(const QString& message);
    void endOfFile();
    void tracksChanged();
    // A user filter chain could not be built and is being skipped.
    void filterError(const QString& message);

private:
    struct SubtitleStream {
        AVCodecContext* ctx = nullptr;
        int track = -1;
        bool isText = false;
    };

    // Demuxer thread
    void demuxLoop(QString url, OpenOptions options, int generation);
    bool openInput(const QString& url, const OpenOptions& options, QString& error);
    void closeInput();
    bool openVideoStream(int streamIndex, bool hwDecoding);
    bool openAudioStream(int streamIndex);
    void closeVideoStream();
    void closeAudioStream();
    void openSubtitleStreams(const OpenOptions& options);
    void performSeek(double target, bool accurate, int direction);
    void prerollSubtitles(double target);
    void decodeSubtitle(SubtitleStream& sub, AVStream* stream, AVPacket* pkt);
    void queueAttachedPicture();
    void buildTrackLists(const OpenOptions& options);
    QString buildMediaInfo() const;

    // Decoder threads
    void videoLoop();
    void audioLoop();
    bool configureAudioFilter(const AVFrame* frame, const AudioOutput::Format& format, double speed);
    bool buildAudioFilter(const AVFrame* frame, const AudioOutput::Format& format, double speed, const QString& userChain);
    void freeAudioFilter();
    double seekTargetFor(int serial) const;
    static AVPixelFormat getHwFormat(AVCodecContext* ctx, const AVPixelFormat* formats);

    // GUI thread
    void refresh();
    void setState(State state);
    void onOpened(int generation);
    void onOpenFailed(int generation, const QString& message);
    void wakeDemuxer();

    VideoSink* m_sink = nullptr;
    State m_state = Closed;
    QString m_url;
    int m_generation = 0; // invalidates queued notifications of closed files
    QTimer m_refreshTimer;

    Clock m_clock;
    AudioOutput m_audio;
    Subtitles m_subtitles;

    // Media description (written by the demuxer thread before mediaOpened,
    // afterwards only touched from the GUI thread)
    double m_duration = 0.0;
    double m_startTime = 0.0;
    bool m_seekable = false;
    bool m_hasVideo = false;
    bool m_hasAudio = false;
    bool m_videoIsStill = false;
    QSize m_videoSize;
    double m_frameRate = 0.0;
    int m_rotation = 0;
    QList<TrackInfo> m_videoTracks;
    QList<TrackInfo> m_audioTracks;
    QList<TrackInfo> m_subtitleTracks;
    QList<ChapterInfo> m_chapters;
    const QList<TrackInfo> m_noTracks;
    const QList<ChapterInfo> m_noChapters;
    int m_currentAudio = -1;
    int m_currentSubtitle = -1;
    QString m_mediaInfo;
    QMap<QString, QString> m_metadata;
    QString m_videoDecoderName;
    QByteArray m_subtitleEncoding;
    double m_subtitleDelay = 0.0;

    // Demuxer state
    AVFormatContext* m_fmt = nullptr;
    std::thread m_demuxThread;
    std::mutex m_demuxMutex;
    std::condition_variable m_demuxCond;
    std::atomic<bool> m_abort { false };
    std::atomic<int> m_serial { 0 };
    std::atomic<bool> m_demuxEof { false };
    struct SeekRequest {
        bool pending = false;
        double target = 0.0;
        bool accurate = true;
        int direction = 0;
    } m_seekRequest;
    int m_audioSwitchRequest = -1;
    std::atomic<double> m_pendingSeek; // absolute pts, NaN if none
    mutable std::mutex m_seekTargetMutex;
    int m_seekTargetSerial = -1;
    double m_seekTarget = 0.0;
    std::map<int, SubtitleStream> m_subtitleStreams;
    bool m_hasTextSubtitles = false;
    bool m_isLocalFile = false;

    // Video decoding
    AVStream* m_videoStream = nullptr;
    AVCodecContext* m_videoCtx = nullptr;
    AVBufferRef* m_hwDevice = nullptr;
    AVPixelFormat m_hwPixFmt = AV_PIX_FMT_NONE;
    QString m_hwName;
    std::atomic<bool> m_hwActive { false };
    std::atomic<bool> m_deinterlaceActive { false };
    PacketQueue m_videoPackets;
    FrameQueue m_videoFrames;
    std::thread m_videoThread;
    std::atomic<int> m_videoDoneSerial { -1 };
    std::atomic<int> m_droppedFrames { 0 };
    std::atomic<int> m_decodedFrames { 0 };

    // Audio decoding
    AVStream* m_audioStream = nullptr;
    AVCodecContext* m_audioCtx = nullptr;
    PacketQueue m_audioPackets;
    std::thread m_audioThread;
    std::atomic<int> m_audioDoneSerial { -1 };
    std::atomic<double> m_speed { 1.0 };
    std::atomic<bool> m_audioNormalize { false };
    std::atomic<double> m_audioBoost { 1.0 };
    std::atomic<int> m_audioFilterGeneration { 0 };
    std::atomic<int> m_deinterlace { 1 };
    std::atomic<bool> m_appleSuperResolution { false };
    std::atomic<bool> m_appleInterpolation { false };
    std::atomic<bool> m_appleSuperResolutionActive { false };
    std::atomic<bool> m_appleInterpolationActive { false };
    std::mutex m_filterMutex; // guards the chains and the mapping below
    bool m_mappingEnabled = false;
    QStringList m_mappingLeft;
    QStringList m_mappingRight;
    OpenOptions m_openOptions;
    std::thread m_scanThread;
    std::atomic<bool> m_scanAbort { false };
    bool m_scanStarted = false;
    QString m_videoFilters;
    QString m_audioFilters;
    std::atomic<int> m_videoFilterGeneration { 0 };
    int m_audioFilterErrorGeneration = -1; // audio thread only
    AVFilterGraph* m_filterGraph = nullptr;
    AVFilterContext* m_filterSrc = nullptr;
    AVFilterContext* m_filterSink = nullptr;

    // Presentation (GUI thread)
    double m_lastFramePts = 0.0;
    double m_lastFrameDuration = 0.04;
    bool m_stepPending = false;
    bool m_stepped = false;
    bool m_atEnd = false;
    int m_eofSerial = -1;
};
