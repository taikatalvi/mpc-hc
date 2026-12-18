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

#include <QByteArray>
#include <QImage>
#include <QRect>
#include <QSize>
#include <QString>
#include <QSet>
#include <QVector>

#include <memory>
#include <mutex>
#include <vector>

extern "C" {
#include <ass/ass.h>
#include <libavcodec/avcodec.h>
}

// Subtitle storage and rendering. Text based formats (SRT, ASS/SSA, WebVTT,
// MOV text, ...) are rendered with libass; bitmap formats (PGS, VobSub, DVB)
// are scaled and blended directly. Every subtitle stream gets its own track,
// all of them are decoded continuously so switching tracks is instant.
//
// Packets are fed from the demuxer thread while rendering happens on the GUI
// thread, hence everything is guarded by one mutex.
class Subtitles
{
public:
    Subtitles();
    ~Subtitles();

    // Drops all tracks and fonts. Called before a new file is opened.
    void reset();
    // Registers an embedded font (Matroska attachment). Must be called before
    // the first track is added.
    void addFont(const QByteArray& name, const QByteArray& data);

    struct EventInfo {
        int id = 0;
        qint64 start = 0;    // milliseconds
        qint64 duration = 0; // milliseconds
        QString text;        // plain text without override tags
    };

    // ASS header (script info and a "Default" style) used for subtitle
    // formats that carry no styling of their own. Empty: decoder default.
    void setPlainTextStyle(const QByteArray& header);

    // Adds a track; returns its index. "styled" is true for native ASS/SSA.
    int addTextTrack(const QByteArray& assHeader, bool styled = true);
    int addBitmapTrack(QSize codedSize);
    // Loads a subtitle file as a new track; returns its index or -1.
    int loadExternal(const QString& path, const QByteArray& fallbackEncoding, QString* title = nullptr);

    // Feeds one decoded subtitle. ptsMs is the absolute presentation time,
    // durationMs is the packet duration (used if the subtitle has none).
    void process(int track, const AVSubtitle& sub, qint64 ptsMs, qint64 durationMs);
    // Forgets bitmap events (after a seek they would never be terminated).
    void flushBitmaps();

    // Text events of a track, ordered by start time (bitmap tracks: none).
    bool isTextTrack(int track) const;
    QVector<EventInfo> events(int track) const;
    // Changes the timing of one event; optionally moves all later events by
    // the same amount (resynchronization).
    bool setEventTiming(int track, int id, qint64 start, qint64 duration, bool shiftFollowing);
    // Writes a text track as .srt or .ass (chosen by the file extension).
    bool save(int track, const QString& path) const;
    // Changes whenever events are added or edited.
    quint64 revision() const;

    void select(int track);
    int selected() const;
    int trackCount() const;

    void setFontScale(double scale);
    // Vertical position in percent (100 = bottom, as authored).
    void setPosition(int percent);

    // Renders the selected track at the given time into an image covering
    // the video rectangle. Returns false if nothing has changed since the
    // last call. A null image means "no subtitle visible".
    bool render(double timeSec, QSize frameSize, QSize videoSize, QImage& image);

    // Time of the previous (-1) / next (+1) subtitle relative to timeSec.
    bool step(double timeSec, int movement, double& target) const;

private:
    struct BitmapRect {
        QImage image;
        QRect rect;
    };
    struct BitmapEvent {
        qint64 start = 0;
        qint64 end = -1; // -1: until the next event
        quint64 id = 0;
        QVector<BitmapRect> rects;
    };
    struct Track {
        ASS_Track* ass = nullptr; // null for bitmap tracks
        int nextReadOrder = 0;
        QSet<QByteArray> seenEvents; // text events already added
        QByteArray header;
        struct TextEvent {
            int id = 0;
            qint64 start = 0;
            qint64 duration = 0;
            QByteArray body; // ",Layer,Style,Name,MarginL,MarginR,MarginV,Effect,Text"
        };
        std::vector<TextEvent> textEvents;
        QSize codedSize;
        std::vector<BitmapEvent> events;
    };

    void ensureLibrary();
    void ensureRenderer();
    void blend(const ASS_Image* img);

    mutable std::mutex m_mutex;
    ASS_Library* m_library = nullptr;
    ASS_Renderer* m_renderer = nullptr;
    std::vector<Track> m_tracks;
    int m_selected = -1;
    double m_fontScale = 1.0;
    int m_position = 100;
    quint64 m_nextEventId = 1;
    quint64 m_revision = 0;
    QByteArray m_plainTextStyle;

    // Render state
    QImage m_image;
    QSize m_lastFrameSize;
    bool m_forceRedraw = true;
    bool m_lastEmpty = true;
    QVector<quint64> m_lastBitmapIds;
};
