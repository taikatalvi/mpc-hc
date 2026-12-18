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

#include <chrono>
#include <mutex>

// Free-running media clock. It advances with wall time scaled by the playback
// speed and is periodically disciplined by the audio output, so the same
// object serves both as audio master clock and as external clock for files
// without (or with exhausted) audio.
class Clock
{
public:
    double get() const {
        std::lock_guard<std::mutex> lock(m_mutex);
        return getLocked();
    }

    void set(double pts) {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_pts = pts;
        m_base = now();
    }

    // Nudge the clock towards the given value. Small errors are low-pass
    // filtered to hide callback jitter, large ones are applied immediately.
    void discipline(double target) {
        std::lock_guard<std::mutex> lock(m_mutex);
        const double current = getLocked();
        const double diff = target - current;
        m_pts = (diff > 0.1 || diff < -0.1) ? target : current + diff * 0.1;
        m_base = now();
    }

    void setPaused(bool paused) {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_pts = getLocked();
        m_base = now();
        m_paused = paused;
    }

    // "Hold" freezes the clock until the first frame after a seek is ready.
    void setHold(bool hold) {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_pts = getLocked();
        m_base = now();
        m_hold = hold;
    }

    void setSpeed(double speed) {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (speed == m_speed) {
            return;
        }
        m_pts = getLocked();
        m_base = now();
        m_speed = speed;
    }

    bool paused() const {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_paused;
    }

    bool hold() const {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_hold;
    }

    bool running() const {
        std::lock_guard<std::mutex> lock(m_mutex);
        return !m_paused && !m_hold;
    }

    double speed() const {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_speed;
    }

private:
    static double now() {
        using namespace std::chrono;
        return duration<double>(steady_clock::now().time_since_epoch()).count();
    }

    double getLocked() const {
        if (m_paused || m_hold) {
            return m_pts;
        }
        return m_pts + (now() - m_base) * m_speed;
    }

    mutable std::mutex m_mutex;
    double m_pts = 0.0;
    double m_base = 0.0;
    double m_speed = 1.0;
    bool m_paused = true;
    bool m_hold = false;
};
