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

#include "Clock.h"

#include <QAudioFormat>
#include <QByteArray>
#include <QIODevice>
#include <QObject>
#include <QThread>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>

class QAudioSink;
class QMediaDevices;

// Audio renderer. Owns a QAudioSink living in a dedicated thread, so that
// playback is not disturbed when the GUI thread is busy (menus, resizing).
// Decoded audio is queued as chunks tagged with their media time; the device
// callback consumes them and disciplines the shared media clock.
class AudioOutput : public QObject
{
    Q_OBJECT

public:
    struct Format {
        int sampleRate = 0;
        int channels = 0;
        bool isFloat = true;
        QByteArray layout = "stereo"; // FFmpeg channel layout name
        int generation = 0; // bumped every time the device is reopened
        bool valid() const { return sampleRate > 0 && channels > 0; }
        int bytesPerFrame() const { return channels * (isFloat ? 4 : 2); }
    };

    explicit AudioOutput(Clock* clock);
    ~AudioOutput() override;

    // Opens the default output device. Returns false if there is none.
    bool start();
    void stop();

    Format format() const;

    // Producer side (audio decoder thread). Blocks while the buffer is full.
    // Returns false if aborted or if the serial is stale.
    bool write(const uint8_t* data, int bytes, double pts, double speed, int serial);
    // Drops everything queued and switches to a new seek serial.
    void flush(int serial);
    void setAbort(bool abort);
    // Realigns the queued audio with the clock (after frame stepping).
    void resync();

    // True if data for the given serial is queued; reports its start time.
    bool hasData(int serial, double* firstPts = nullptr) const;
    bool isEmpty() const;
    double latency() const { return m_latency.load(); }

    void setVolume(double volume) { m_volume.store(volume); }
    void setMuted(bool muted) { m_muted.store(muted); }
    void setDelay(double seconds) { m_delay.store(seconds); }
    // Use the speaker layout of the device (5.1 / 7.1) instead of stereo.
    // Takes effect when the device is (re)opened.
    void setMultichannel(bool enabled) { m_multichannel.store(enabled); }
    // Reopens the device if it is running (after a settings change).
    void restart();
    double delay() const { return m_delay.load(); }

signals:
    void deviceChanged();

private:
    class Device;
    friend class Device;

    struct Chunk {
        QByteArray data;
        qsizetype offset = 0;
        double pts = 0.0;
        double speed = 1.0;
        int serial = 0;
    };

    Q_INVOKABLE bool openDevice();
    Q_INVOKABLE void closeDevice();
    void reopenDevice();
    qint64 fill(char* out, qint64 len);

    Clock* m_clock;
    QThread m_thread;
    QAudioSink* m_sink = nullptr;
    Device* m_device = nullptr;
    QMediaDevices* m_mediaDevices = nullptr;

    mutable std::mutex m_mutex;
    std::condition_variable m_cond;
    std::deque<Chunk> m_chunks;
    qint64 m_queuedBytes = 0;
    qint64 m_limitBytes = 0;
    int m_serial = 0;
    bool m_abort = false;
    bool m_needSync = true;
    Format m_format;

    std::atomic<double> m_volume { 1.0 };
    std::atomic<bool> m_muted { false };
    std::atomic<double> m_delay { 0.0 };
    std::atomic<double> m_latency { 0.0 };
    std::atomic<bool> m_multichannel { false };
};
