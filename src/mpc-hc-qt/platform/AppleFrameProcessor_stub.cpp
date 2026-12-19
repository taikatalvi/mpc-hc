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

#include "AppleFrameProcessor.h"

// Systems other than macOS: nothing is available.
struct AppleFrameProcessor::Impl {};
AppleFrameProcessor::AppleFrameProcessor() : d(nullptr) {}
AppleFrameProcessor::~AppleFrameProcessor() {}
bool AppleFrameProcessor::isAvailable() { return false; }
double AppleFrameProcessor::upscaleFactor(int, int) { return 0.0; }
bool AppleFrameProcessor::canInterpolate(int, int) { return false; }
bool AppleFrameProcessor::acceptsFormat(int, int) { return false; }
AVFrame* AppleFrameProcessor::upscale(const AVFrame*, double*) { return nullptr; }
AVFrame* AppleFrameProcessor::interpolate(const AVFrame*, const AVFrame*) { return nullptr; }
void AppleFrameProcessor::reset() {}
