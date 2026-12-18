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

#include "AudioOutput.h"

#include <QAudioDevice>
#include <QAudioSink>
#include <QMediaDevices>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace
{
    // Queue roughly this much audio ahead of the device.
    constexpr double kQueueSeconds = 0.25;
    // Requested device buffer length.
    constexpr double kDeviceBufferSeconds = 0.08;
    // Tolerated start-up misalignment between audio and the clock.
    constexpr double kSyncThreshold = 0.02;
}

class AudioOutput::Device : public QIODevice
{
public:
    explicit Device(AudioOutput* owner) : m_owner(owner) {}

    bool isSequential() const override { return true; }
    qint64 bytesAvailable() const override { return 1 << 20; }

protected:
    qint64 readData(char* data, qint64 maxlen) override { return m_owner->fill(data, maxlen); }
    qint64 writeData(const char*, qint64) override { return -1; }

private:
    AudioOutput* m_owner;
};

AudioOutput::AudioOutput(Clock* clock)
    : m_clock(clock)
{
    m_thread.setObjectName(QStringLiteral("AudioOutput"));
    moveToThread(&m_thread);
    m_thread.start(QThread::HighPriority);
}

AudioOutput::~AudioOutput()
{
    stop();
    m_thread.quit();
    m_thread.wait();
}

bool AudioOutput::start()
{
    bool ok = false;
    QMetaObject::invokeMethod(this, "openDevice", Qt::BlockingQueuedConnection, Q_RETURN_ARG(bool, ok));
    return ok;
}

void AudioOutput::stop()
{
    setAbort(true);
    QMetaObject::invokeMethod(this, "closeDevice", Qt::BlockingQueuedConnection);
    setAbort(false);
    flush(0);
}

AudioOutput::Format AudioOutput::format() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_format;
}

bool AudioOutput::openDevice()
{
    closeDevice();

    if (!m_mediaDevices) {
        m_mediaDevices = new QMediaDevices(this);
        connect(m_mediaDevices, &QMediaDevices::audioOutputsChanged, this, &AudioOutput::reopenDevice);
    }

    const QAudioDevice device = QMediaDevices::defaultAudioOutput();
    if (device.isNull()) {
        return false;
    }

    QAudioFormat format = device.preferredFormat();
    if (format.sampleRate() <= 0) {
        format.setSampleRate(48000);
    }
    // Stereo by default (mono on mono-only devices). With multichannel output
    // enabled the layout follows the device: Qt orders 5.1 and 7.1 channels
    // like FFmpeg's "5.1(back)" and "7.1" layouts.
    const int deviceChannels = device.preferredFormat().channelCount();
    QByteArray layout = "stereo";
    if (device.maximumChannelCount() < 2) {
        format.setChannelConfig(QAudioFormat::ChannelConfigMono);
        layout = "mono";
    } else if (m_multichannel.load() && deviceChannels >= 8) {
        format.setChannelConfig(QAudioFormat::ChannelConfigSurround7Dot1);
        layout = "7.1";
    } else if (m_multichannel.load() && deviceChannels >= 6) {
        format.setChannelConfig(QAudioFormat::ChannelConfigSurround5Dot1);
        layout = "5.1(back)";
    } else {
        format.setChannelConfig(QAudioFormat::ChannelConfigStereo);
    }
    format.setSampleFormat(QAudioFormat::Float);
    if (!device.isFormatSupported(format) && format.channelCount() > 2) {
        format.setChannelConfig(QAudioFormat::ChannelConfigStereo);
        layout = "stereo";
    }
    if (!device.isFormatSupported(format)) {
        format.setSampleFormat(QAudioFormat::Int16);
        if (!device.isFormatSupported(format)) {
            format = device.preferredFormat();
            if (format.sampleFormat() != QAudioFormat::Float && format.sampleFormat() != QAudioFormat::Int16) {
                return false;
            }
            if (format.channelCount() > 2) {
                return false;
            }
            layout = format.channelCount() == 1 ? "mono" : "stereo";
        }
    }

    Format fmt;
    fmt.sampleRate = format.sampleRate();
    fmt.channels = format.channelCount();
    fmt.isFloat = format.sampleFormat() == QAudioFormat::Float;
    fmt.layout = layout;

    m_sink = new QAudioSink(device, format, this);
    m_sink->setBufferSize(int(kDeviceBufferSeconds * fmt.sampleRate) * fmt.bytesPerFrame());
    m_device = new Device(this);
    m_device->open(QIODevice::ReadOnly | QIODevice::Unbuffered);

    {
        std::lock_guard<std::mutex> lock(m_mutex);
        fmt.generation = m_format.generation + 1;
        m_format = fmt;
        m_limitBytes = qint64(kQueueSeconds * fmt.sampleRate) * fmt.bytesPerFrame();
        m_chunks.clear();
        m_queuedBytes = 0;
        m_needSync = true;
        m_cond.notify_all();
    }

    m_sink->start(m_device);
    if (m_sink->error() != QAudio::NoError) {
        closeDevice();
        return false;
    }

    const int bufferBytes = m_sink->bufferSize();
    m_latency.store(bufferBytes > 0 ? double(bufferBytes) / fmt.bytesPerFrame() / fmt.sampleRate : kDeviceBufferSeconds);
    return true;
}

void AudioOutput::closeDevice()
{
    if (m_sink) {
        m_sink->stop();
        delete m_sink;
        m_sink = nullptr;
    }
    if (m_device) {
        delete m_device;
        m_device = nullptr;
    }
    std::lock_guard<std::mutex> lock(m_mutex);
    const int generation = m_format.generation;
    m_format = Format();
    m_format.generation = generation;
    m_cond.notify_all();
}

void AudioOutput::restart()
{
    QMetaObject::invokeMethod(this, [this] { reopenDevice(); }, Qt::QueuedConnection);
}

void AudioOutput::reopenDevice()
{
    // The default device may have changed (e.g. headphones were plugged in).
    if (!m_sink) {
        return;
    }
    if (openDevice()) {
        emit deviceChanged();
    }
}

bool AudioOutput::write(const uint8_t* data, int bytes, double pts, double speed, int serial)
{
    std::unique_lock<std::mutex> lock(m_mutex);
    m_cond.wait(lock, [&] {
        return m_abort || serial != m_serial || !m_format.valid() || m_queuedBytes < m_limitBytes;
    });
    if (m_abort || serial != m_serial || !m_format.valid()) {
        return false;
    }
    Chunk chunk;
    chunk.data = QByteArray(reinterpret_cast<const char*>(data), bytes);
    chunk.pts = pts;
    chunk.speed = speed;
    chunk.serial = serial;
    m_queuedBytes += bytes;
    m_chunks.push_back(std::move(chunk));
    return true;
}

void AudioOutput::flush(int serial)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_chunks.clear();
    m_queuedBytes = 0;
    m_serial = serial;
    m_needSync = true;
    m_cond.notify_all();
}

void AudioOutput::setAbort(bool abort)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_abort = abort;
    m_cond.notify_all();
}

void AudioOutput::resync()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_needSync = true;
}

bool AudioOutput::hasData(int serial, double* firstPts) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    for (const Chunk& chunk : m_chunks) {
        if (chunk.serial == serial) {
            if (firstPts) {
                const double consumed = m_format.valid()
                                        ? double(chunk.offset) / m_format.bytesPerFrame() / m_format.sampleRate
                                        : 0.0;
                *firstPts = chunk.pts + consumed * chunk.speed;
            }
            return true;
        }
    }
    return false;
}

bool AudioOutput::isEmpty() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_chunks.empty();
}

// Called by the audio backend whenever the device wants more data.
qint64 AudioOutput::fill(char* out, qint64 len)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_format.valid() || len <= 0) {
        return 0;
    }

    const int frameBytes = m_format.bytesPerFrame();
    const double bytesPerSecond = double(frameBytes) * m_format.sampleRate;
    len -= len % frameBytes;

    if (!m_clock->running()) {
        std::memset(out, 0, size_t(len));
        return len;
    }

    const double latency = m_latency.load();
    const double delay = m_delay.load();
    const float gain = m_muted.load() ? 0.0f : float(m_volume.load());

    qint64 written = 0;
    qint64 dataEnd = -1;
    double endPts = 0.0;
    double endSpeed = 1.0;
    bool consumed = false;

    while (written < len && !m_chunks.empty()) {
        Chunk& chunk = m_chunks.front();
        if (chunk.serial != m_serial || chunk.offset >= chunk.data.size()) {
            m_queuedBytes -= chunk.data.size() - chunk.offset;
            m_chunks.pop_front();
            consumed = true;
            continue;
        }

        if (m_needSync) {
            // Media time that will be audible when the data written now
            // reaches the speakers.
            const double audibleAt = m_clock->get() + (latency + written / bytesPerSecond) * chunk.speed;
            const double chunkPts = chunk.pts + delay + (chunk.offset / bytesPerSecond) * chunk.speed;
            const double gap = chunkPts - audibleAt;
            if (gap > kSyncThreshold) {
                // Audio is early: pad with silence.
                qint64 silence = qint64(gap / chunk.speed * m_format.sampleRate) * frameBytes;
                const bool covered = silence <= len - written;
                silence = std::min(silence, len - written);
                std::memset(out + written, 0, size_t(silence));
                written += silence;
                if (covered) {
                    m_needSync = false;
                }
                continue;
            }
            if (gap < -kSyncThreshold) {
                // Audio is late: skip ahead.
                qint64 drop = qint64(-gap / chunk.speed * m_format.sampleRate) * frameBytes;
                const qint64 remaining = chunk.data.size() - chunk.offset;
                if (drop >= remaining) {
                    m_queuedBytes -= remaining;
                    m_chunks.pop_front();
                    consumed = true;
                    continue;
                }
                chunk.offset += drop;
                m_queuedBytes -= drop;
                consumed = true;
            }
            m_needSync = false;
        }

        const qint64 n = std::min<qint64>(len - written, chunk.data.size() - chunk.offset);
        const char* src = chunk.data.constData() + chunk.offset;
        if (gain == 1.0f) {
            std::memcpy(out + written, src, size_t(n));
        } else if (m_format.isFloat) {
            const float* in = reinterpret_cast<const float*>(src);
            float* dst = reinterpret_cast<float*>(out + written);
            for (qint64 i = 0, count = n / 4; i < count; i++) {
                dst[i] = in[i] * gain;
            }
        } else {
            const qint16* in = reinterpret_cast<const qint16*>(src);
            qint16* dst = reinterpret_cast<qint16*>(out + written);
            for (qint64 i = 0, count = n / 2; i < count; i++) {
                dst[i] = qint16(std::lround(in[i] * gain));
            }
        }
        chunk.offset += n;
        m_queuedBytes -= n;
        written += n;
        consumed = true;

        dataEnd = written;
        endPts = chunk.pts + delay + (chunk.offset / bytesPerSecond) * chunk.speed;
        endSpeed = chunk.speed;
    }

    if (written < len) {
        // Underrun (or end of stream): the clock keeps running freely and the
        // audio realigns itself when more data arrives.
        std::memset(out + written, 0, size_t(len - written));
        m_needSync = true;
    }

    if (dataEnd >= 0 && !m_needSync) {
        m_clock->setSpeed(endSpeed);
        m_clock->discipline(endPts - (latency + dataEnd / bytesPerSecond) * endSpeed);
    } else if (dataEnd >= 0) {
        m_clock->setSpeed(endSpeed);
    }

    if (consumed) {
        m_cond.notify_all();
    }
    return len;
}
