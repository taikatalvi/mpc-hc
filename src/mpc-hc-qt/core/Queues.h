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

#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/frame.h>
}

// Thread-safe queue of demuxed packets. Every packet carries the seek serial
// that was current when it was queued, so decoders can detect discontinuities.
// A null packet is a drain request (end of stream).
class PacketQueue
{
public:
    struct Item {
        AVPacket* pkt = nullptr;
        int serial = 0;
    };

    ~PacketQueue() { flush(); }

    void put(AVPacket* pkt, int serial) {
        std::lock_guard<std::mutex> lock(m_mutex);
        Item item;
        item.serial = serial;
        if (pkt) {
            item.pkt = av_packet_alloc();
            av_packet_move_ref(item.pkt, pkt);
            m_bytes += item.pkt->size;
            m_duration += item.pkt->duration;
        }
        m_items.push_back(item);
        m_cond.notify_one();
    }

    // Blocks until a packet is available. Returns false when aborted.
    bool get(Item& out) {
        std::unique_lock<std::mutex> lock(m_mutex);
        m_cond.wait(lock, [this] { return m_abort || !m_items.empty(); });
        if (m_abort) {
            return false;
        }
        out = m_items.front();
        m_items.pop_front();
        if (out.pkt) {
            m_bytes -= out.pkt->size;
            m_duration -= out.pkt->duration;
        }
        return true;
    }

    void flush() {
        std::lock_guard<std::mutex> lock(m_mutex);
        for (Item& item : m_items) {
            av_packet_free(&item.pkt);
        }
        m_items.clear();
        m_bytes = 0;
        m_duration = 0;
    }

    void setAbort(bool abort) {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_abort = abort;
        m_cond.notify_all();
    }

    size_t count() const {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_items.size();
    }

    int64_t bytes() const {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_bytes;
    }

    // Queued duration in stream time base units.
    int64_t duration() const {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_duration;
    }

private:
    mutable std::mutex m_mutex;
    std::condition_variable m_cond;
    std::deque<Item> m_items;
    int64_t m_bytes = 0;
    int64_t m_duration = 0;
    bool m_abort = false;
};

// Bounded queue of decoded video frames waiting for presentation.
class FrameQueue
{
public:
    struct Item {
        AVFrame* frame = nullptr;
        double pts = 0.0;
        double duration = 0.0;
        int serial = 0;
    };

    explicit FrameQueue(size_t capacity = 4) : m_capacity(capacity) {}
    ~FrameQueue() { flush(); }

    // Blocks while the queue is full. Takes ownership of the frame. Returns
    // false (and frees the frame) if aborted or if the serial became stale
    // while waiting.
    bool push(AVFrame* frame, double pts, double duration, int serial, const std::atomic<int>& currentSerial) {
        std::unique_lock<std::mutex> lock(m_mutex);
        m_cond.wait(lock, [&] {
            return m_abort || m_items.size() < m_capacity || currentSerial.load() != serial;
        });
        if (m_abort || currentSerial.load() != serial) {
            lock.unlock();
            av_frame_free(&frame);
            return false;
        }
        m_items.push_back({ frame, pts, duration, serial });
        return true;
    }

    bool peek(Item& out, size_t index = 0) const {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (index >= m_items.size()) {
            return false;
        }
        out = m_items[index];
        return true;
    }

    // Removes the head; the caller owns the returned frame.
    AVFrame* pop() {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_items.empty()) {
            return nullptr;
        }
        AVFrame* frame = m_items.front().frame;
        m_items.pop_front();
        m_cond.notify_all();
        return frame;
    }

    void flush() {
        std::lock_guard<std::mutex> lock(m_mutex);
        for (Item& item : m_items) {
            av_frame_free(&item.frame);
        }
        m_items.clear();
        m_cond.notify_all();
    }

    // Wake up a producer blocked in push() so it can re-check the serial.
    void wake() {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_cond.notify_all();
    }

    void setAbort(bool abort) {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_abort = abort;
        m_cond.notify_all();
    }

    size_t count() const {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_items.size();
    }

private:
    mutable std::mutex m_mutex;
    std::condition_variable m_cond;
    std::deque<Item> m_items;
    size_t m_capacity;
    bool m_abort = false;
};
