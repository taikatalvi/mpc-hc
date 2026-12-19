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

extern "C" {
#include <libavutil/frame.h>
#include <libavutil/pixfmt.h>
}

#import <Foundation/Foundation.h>
#import <CoreMedia/CoreMedia.h>
#import <CoreVideo/CoreVideo.h>
#import <VideoToolbox/VideoToolbox.h>

#include <cstring>

// The low latency processors appeared in the macOS 26 SDK.
#if __has_include(<VideoToolbox/VTFrameProcessor_LowLatencySuperResolutionScaler.h>)
#define MPC_HAVE_FRAME_PROCESSORS 1
#else
#define MPC_HAVE_FRAME_PROCESSORS 0
#endif

#if MPC_HAVE_FRAME_PROCESSORS

namespace
{
    const OSType kFormat = kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange;

    bool hasFormat(NSArray<NSNumber*>* formats)
    {
        for (NSNumber* format in formats) {
            if (format.unsignedIntValue == kFormat) {
                return true;
            }
        }
        return false;
    }

    CVPixelBufferRef createBuffer(NSDictionary* attributes, int width, int height)
    {
        NSMutableDictionary* all = attributes ? [attributes mutableCopy] : [NSMutableDictionary dictionary];
        all[(id)kCVPixelBufferIOSurfacePropertiesKey] = @{};
        CVPixelBufferRef buffer = nullptr;
        if (CVPixelBufferCreate(kCFAllocatorDefault, size_t(width), size_t(height), kFormat,
                                (__bridge CFDictionaryRef)all, &buffer) != kCVReturnSuccess) {
            return nullptr;
        }
        return buffer;
    }

    // Copies an NV12 or planar 4:2:0 frame into a pixel buffer.
    bool copyIn(CVPixelBufferRef buffer, const AVFrame* frame)
    {
        if (CVPixelBufferLockBaseAddress(buffer, 0) != kCVReturnSuccess) {
            return false;
        }
        const int width = frame->width;
        const int height = frame->height;
        const int chromaW = (width + 1) / 2;
        const int chromaH = (height + 1) / 2;

        uint8_t* luma = static_cast<uint8_t*>(CVPixelBufferGetBaseAddressOfPlane(buffer, 0));
        const size_t lumaStride = CVPixelBufferGetBytesPerRowOfPlane(buffer, 0);
        for (int y = 0; y < height; y++) {
            memcpy(luma + y * lumaStride, frame->data[0] + y * frame->linesize[0], size_t(width));
        }
        uint8_t* chroma = static_cast<uint8_t*>(CVPixelBufferGetBaseAddressOfPlane(buffer, 1));
        const size_t chromaStride = CVPixelBufferGetBytesPerRowOfPlane(buffer, 1);
        if (frame->format == AV_PIX_FMT_NV12) {
            for (int y = 0; y < chromaH; y++) {
                memcpy(chroma + y * chromaStride, frame->data[1] + y * frame->linesize[1], size_t(chromaW) * 2);
            }
        } else {
            for (int y = 0; y < chromaH; y++) {
                const uint8_t* u = frame->data[1] + y * frame->linesize[1];
                const uint8_t* v = frame->data[2] + y * frame->linesize[2];
                uint8_t* row = chroma + y * chromaStride;
                for (int x = 0; x < chromaW; x++) {
                    row[2 * x] = u[x];
                    row[2 * x + 1] = v[x];
                }
            }
        }
        CVPixelBufferUnlockBaseAddress(buffer, 0);
        return true;
    }

    // Makes an NV12 frame from a pixel buffer; timing and color properties
    // come from "properties".
    AVFrame* copyOut(CVPixelBufferRef buffer, const AVFrame* properties)
    {
        AVFrame* frame = av_frame_alloc();
        if (!frame) {
            return nullptr;
        }
        frame->format = AV_PIX_FMT_NV12;
        frame->width = int(CVPixelBufferGetWidth(buffer));
        frame->height = int(CVPixelBufferGetHeight(buffer));
        if (av_frame_get_buffer(frame, 0) < 0
                || CVPixelBufferLockBaseAddress(buffer, kCVPixelBufferLock_ReadOnly) != kCVReturnSuccess) {
            av_frame_free(&frame);
            return nullptr;
        }
        for (int plane = 0; plane < 2; plane++) {
            const uint8_t* source = static_cast<const uint8_t*>(CVPixelBufferGetBaseAddressOfPlane(buffer, size_t(plane)));
            const size_t stride = CVPixelBufferGetBytesPerRowOfPlane(buffer, size_t(plane));
            const int rows = plane == 0 ? frame->height : (frame->height + 1) / 2;
            const int bytes = plane == 0 ? frame->width : ((frame->width + 1) / 2) * 2;
            for (int y = 0; y < rows; y++) {
                memcpy(frame->data[plane] + y * frame->linesize[plane], source + size_t(y) * stride, size_t(bytes));
            }
        }
        CVPixelBufferUnlockBaseAddress(buffer, kCVPixelBufferLock_ReadOnly);
        av_frame_copy_props(frame, properties);
        return frame;
    }

    CMTime frameTime(const AVFrame* frame, int64_t fallback)
    {
        return CMTimeMake(frame->pts != AV_NOPTS_VALUE ? frame->pts : fallback, 1000000);
    }
}

struct AppleFrameProcessor::Impl {
    // Super resolution session
    VTFrameProcessor* scaler = nil;
    int scalerWidth = 0;
    int scalerHeight = 0;
    double scalerFactor = 0.0;
    CVPixelBufferRef scalerSource = nullptr;
    CVPixelBufferRef scalerDestination = nullptr;
    bool scalerFailed = false;

    // Frame interpolation session
    VTFrameProcessor* interpolator = nil;
    int interpolatorWidth = 0;
    int interpolatorHeight = 0;
    CVPixelBufferRef frames[2] = { nullptr, nullptr };
    CVPixelBufferRef middle = nullptr;
    int latest = -1;          // index of the buffer holding the newest frame
    int64_t latestPts = 0;
    bool interpolatorFailed = false;
    int64_t counter = 0;

    void closeScaler()
    {
        if (scaler) {
            [scaler endSession];
            scaler = nil;
        }
        CVPixelBufferRelease(scalerSource);
        CVPixelBufferRelease(scalerDestination);
        scalerSource = scalerDestination = nullptr;
        scalerWidth = scalerHeight = 0;
    }

    void closeInterpolator()
    {
        if (interpolator) {
            [interpolator endSession];
            interpolator = nil;
        }
        CVPixelBufferRelease(frames[0]);
        CVPixelBufferRelease(frames[1]);
        CVPixelBufferRelease(middle);
        frames[0] = frames[1] = middle = nullptr;
        interpolatorWidth = interpolatorHeight = 0;
        latest = -1;
    }
};

AppleFrameProcessor::AppleFrameProcessor()
    : d(new Impl)
{
}

AppleFrameProcessor::~AppleFrameProcessor()
{
    @autoreleasepool {
        d->closeScaler();
        d->closeInterpolator();
    }
    delete d;
}

bool AppleFrameProcessor::isAvailable()
{
    if (@available(macOS 26.0, *)) {
        return VTLowLatencySuperResolutionScalerConfiguration.supported
               || VTLowLatencyFrameInterpolationConfiguration.supported;
    }
    return false;
}

double AppleFrameProcessor::upscaleFactor(int width, int height)
{
    if (@available(macOS 26.0, *)) {
        @autoreleasepool {
            if (!VTLowLatencySuperResolutionScalerConfiguration.supported || width < 1 || height < 1) {
                return 0.0;
            }
            const CMVideoDimensions maximum = VTLowLatencySuperResolutionScalerConfiguration.maximumDimensions;
            const CMVideoDimensions minimum = VTLowLatencySuperResolutionScalerConfiguration.minimumDimensions;
            if (width > maximum.width || height > maximum.height || width < minimum.width || height < minimum.height) {
                return 0.0;
            }
            // The largest factor up to 2: more than that is left to the
            // scaler of the renderer.
            double best = 0.0;
            for (NSNumber* factor in [VTLowLatencySuperResolutionScalerConfiguration
                                      supportedScaleFactorsForFrameWidth:width frameHeight:height]) {
                if (factor.doubleValue <= 2.0 && factor.doubleValue > best) {
                    best = factor.doubleValue;
                }
            }
            return best;
        }
    }
    return 0.0;
}

bool AppleFrameProcessor::canInterpolate(int width, int height)
{
    if (@available(macOS 26.0, *)) {
        // Larger pictures are accepted by the configuration but not processed.
        return VTLowLatencyFrameInterpolationConfiguration.supported
               && width >= 96 && height >= 96 && width <= 1920 && height <= 1088;
    }
    return false;
}

bool AppleFrameProcessor::acceptsFormat(int pixelFormat, int colorRange)
{
    return (pixelFormat == AV_PIX_FMT_NV12 || pixelFormat == AV_PIX_FMT_YUV420P) && colorRange != AVCOL_RANGE_JPEG;
}

AVFrame* AppleFrameProcessor::upscale(const AVFrame* frame, double* factor)
{
    if (@available(macOS 26.0, *)) {
        @autoreleasepool {
            if (d->scalerFailed || !frame || !acceptsFormat(frame->format, frame->color_range)) {
                return nullptr;
            }
            if (!d->scaler || d->scalerWidth != frame->width || d->scalerHeight != frame->height) {
                d->closeScaler();
                const double wanted = upscaleFactor(frame->width, frame->height);
                if (wanted <= 1.0) {
                    return nullptr;
                }
                VTLowLatencySuperResolutionScalerConfiguration* configuration =
                    [[VTLowLatencySuperResolutionScalerConfiguration alloc] initWithFrameWidth:frame->width
                                                                                  frameHeight:frame->height
                                                                                  scaleFactor:float(wanted)];
                if (!configuration || !hasFormat(configuration.frameSupportedPixelFormats)) {
                    d->scalerFailed = true;
                    return nullptr;
                }
                VTFrameProcessor* processor = [[VTFrameProcessor alloc] init];
                NSError* error = nil;
                if (![processor startSessionWithConfiguration:configuration error:&error]) {
                    NSLog(@"MPC-HC: super resolution is not available: %@", error.localizedDescription);
                    d->scalerFailed = true;
                    return nullptr;
                }
                d->scaler = processor;
                d->scalerWidth = frame->width;
                d->scalerHeight = frame->height;
                d->scalerFactor = wanted;
                d->scalerSource = createBuffer(configuration.sourcePixelBufferAttributes, frame->width, frame->height);
                d->scalerDestination = createBuffer(configuration.destinationPixelBufferAttributes,
                                                    int(frame->width * wanted + 0.5), int(frame->height * wanted + 0.5));
                if (!d->scalerSource || !d->scalerDestination) {
                    d->closeScaler();
                    d->scalerFailed = true;
                    return nullptr;
                }
            }
            if (!copyIn(d->scalerSource, frame)) {
                return nullptr;
            }
            const CMTime time = frameTime(frame, d->counter++);
            VTFrameProcessorFrame* source = [[VTFrameProcessorFrame alloc] initWithBuffer:d->scalerSource presentationTimeStamp:time];
            VTFrameProcessorFrame* destination = [[VTFrameProcessorFrame alloc] initWithBuffer:d->scalerDestination presentationTimeStamp:time];
            VTLowLatencySuperResolutionScalerParameters* parameters =
                [[VTLowLatencySuperResolutionScalerParameters alloc] initWithSourceFrame:source destinationFrame:destination];
            NSError* error = nil;
            if (!source || !destination || !parameters || ![d->scaler processWithParameters:parameters error:&error]) {
                NSLog(@"MPC-HC: super resolution failed: %@", error.localizedDescription);
                d->closeScaler();
                d->scalerFailed = true;
                return nullptr;
            }
            if (factor) {
                *factor = d->scalerFactor;
            }
            return copyOut(d->scalerDestination, frame);
        }
    }
    return nullptr;
}

AVFrame* AppleFrameProcessor::interpolate(const AVFrame* previous, const AVFrame* current)
{
    if (@available(macOS 26.0, *)) {
        @autoreleasepool {
            if (d->interpolatorFailed || !previous || !current
                    || previous->width != current->width || previous->height != current->height
                    || !acceptsFormat(previous->format, previous->color_range)
                    || !acceptsFormat(current->format, current->color_range)
                    || !canInterpolate(current->width, current->height)) {
                return nullptr;
            }
            if (!d->interpolator || d->interpolatorWidth != current->width || d->interpolatorHeight != current->height) {
                d->closeInterpolator();
                VTLowLatencyFrameInterpolationConfiguration* configuration =
                    [[VTLowLatencyFrameInterpolationConfiguration alloc] initWithFrameWidth:current->width
                                                                               frameHeight:current->height
                                                                numberOfInterpolatedFrames:1];
                if (!configuration || !hasFormat(configuration.frameSupportedPixelFormats)) {
                    d->interpolatorFailed = true;
                    return nullptr;
                }
                VTFrameProcessor* processor = [[VTFrameProcessor alloc] init];
                NSError* error = nil;
                if (![processor startSessionWithConfiguration:configuration error:&error]) {
                    NSLog(@"MPC-HC: frame interpolation is not available: %@", error.localizedDescription);
                    d->interpolatorFailed = true;
                    return nullptr;
                }
                d->interpolator = processor;
                d->interpolatorWidth = current->width;
                d->interpolatorHeight = current->height;
                d->frames[0] = createBuffer(configuration.sourcePixelBufferAttributes, current->width, current->height);
                d->frames[1] = createBuffer(configuration.sourcePixelBufferAttributes, current->width, current->height);
                d->middle = createBuffer(configuration.destinationPixelBufferAttributes, current->width, current->height);
                if (!d->frames[0] || !d->frames[1] || !d->middle) {
                    d->closeInterpolator();
                    d->interpolatorFailed = true;
                    return nullptr;
                }
            }
            // The previous frame normally is the one that was "current" in
            // the last call and is still in one of the two buffers.
            int previousIndex = d->latest;
            if (previousIndex < 0 || d->latestPts != previous->pts) {
                previousIndex = 0;
                if (!copyIn(d->frames[0], previous)) {
                    return nullptr;
                }
            }
            const int currentIndex = 1 - previousIndex;
            if (!copyIn(d->frames[currentIndex], current)) {
                return nullptr;
            }
            d->latest = currentIndex;
            d->latestPts = current->pts;

            const CMTime previousTime = frameTime(previous, d->counter);
            const CMTime currentTime = frameTime(current, d->counter + 2);
            d->counter += 2;
            const CMTime middleTime = CMTimeMake((previousTime.value + currentTime.value) / 2, previousTime.timescale);
            VTFrameProcessorFrame* previousFrame = [[VTFrameProcessorFrame alloc] initWithBuffer:d->frames[previousIndex] presentationTimeStamp:previousTime];
            VTFrameProcessorFrame* currentFrame = [[VTFrameProcessorFrame alloc] initWithBuffer:d->frames[currentIndex] presentationTimeStamp:currentTime];
            VTFrameProcessorFrame* middleFrame = [[VTFrameProcessorFrame alloc] initWithBuffer:d->middle presentationTimeStamp:middleTime];
            if (!previousFrame || !currentFrame || !middleFrame) {
                return nullptr;
            }
            VTLowLatencyFrameInterpolationParameters* parameters =
                [[VTLowLatencyFrameInterpolationParameters alloc] initWithSourceFrame:currentFrame
                                                                       previousFrame:previousFrame
                                                                  interpolationPhase:@[@0.5f]
                                                                   destinationFrames:@[middleFrame]];
            NSError* error = nil;
            if (!parameters || ![d->interpolator processWithParameters:parameters error:&error]) {
                NSLog(@"MPC-HC: frame interpolation failed: %@", error.localizedDescription);
                d->closeInterpolator();
                d->interpolatorFailed = true;
                return nullptr;
            }
            return copyOut(d->middle, current);
        }
    }
    return nullptr;
}

void AppleFrameProcessor::reset()
{
    @autoreleasepool {
        d->closeScaler();
        d->closeInterpolator();
        d->scalerFailed = false;
        d->interpolatorFailed = false;
    }
}

#else // SDK without the frame processors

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

#endif
