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

struct AVFrame;

// Neural super resolution and frame interpolation of macOS (VideoToolbox
// "low latency" frame processors, macOS 26 or newer on Apple silicon). On
// other systems every function reports that nothing is available.
//
// The processors take 8 bit 4:2:0 video range frames. Super resolution is
// limited to small pictures (up to 1280 pixels) and fixed factors, frame
// interpolation to about 1080p. One instance belongs to one thread.
class AppleFrameProcessor
{
public:
    AppleFrameProcessor();
    ~AppleFrameProcessor();
    AppleFrameProcessor(const AppleFrameProcessor&) = delete;
    AppleFrameProcessor& operator=(const AppleFrameProcessor&) = delete;

    static bool isAvailable();
    // Factor a picture of this size would be enlarged by (0: not supported).
    static double upscaleFactor(int width, int height);
    static bool canInterpolate(int width, int height);
    // Whether frames of this FFmpeg pixel format can be processed.
    static bool acceptsFormat(int pixelFormat, int colorRange);

    // Both return a new NV12 frame with the properties of the input (the
    // current frame in case of interpolate), or null if the frame cannot be
    // processed. "factor" receives the enlargement that was applied.
    AVFrame* upscale(const AVFrame* frame, double* factor = nullptr);
    AVFrame* interpolate(const AVFrame* previous, const AVFrame* current);

    // Forgets the sessions (after a seek or a change of the video size).
    void reset();

private:
    struct Impl;
    Impl* d;
};
