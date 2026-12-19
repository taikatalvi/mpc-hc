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

#include "VideoWidget.h"

#include "../core/MediaUtils.h"

#include <QMouseEvent>
#include <QOpenGLContext>
#include <QPainter>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

extern "C" {
#include <libavutil/dict.h>
#include <libavutil/imgutils.h>
#include <libavutil/pixdesc.h>
}

#ifndef GL_R16
#define GL_R16 0x822A
#endif
#ifndef GL_RG16
#define GL_RG16 0x822C
#endif

namespace
{
    const char* kVertexShader = R"(
in vec2 position;
out vec2 uv;
uniform vec4 texRotation;
uniform float flipY; // 1.0 when drawing to the screen, 0.0 for render targets
void main()
{
    vec2 p = vec2(position.x, mix(position.y, 1.0 - position.y, flipY)) - 0.5;
    uv = vec2(dot(texRotation.xy, p), dot(texRotation.zw, p)) + 0.5;
    gl_Position = vec4(position * 2.0 - 1.0, 0.0, 1.0);
}
)";

    const char* kSampleFunction = R"(
in vec2 uv;
out vec4 fragColor;
uniform int resizer;     // 0: bilinear, 1: bicubic (Catmull-Rom), 2: edge adaptive (FSR EASU)

// Edge adaptive spatial upsampling: the EASU pass of AMD FidelityFX Super
// Resolution 1.0 (Copyright (c) 2021 Advanced Micro Devices, Inc., MIT
// license), rewritten for GLSL 3.30. Twelve texels around the sample are
// combined with a Lanczos like kernel that is stretched along the local edge.
float easuLuma(vec3 c)
{
    return c.b * 0.5 + (c.r * 0.5 + c.g);
}

void easuSet(inout vec2 dir, inout float len, float w, float lA, float lB, float lC, float lD, float lE)
{
    //   a
    // b c d
    //   e
    float dc = lD - lC;
    float cb = lC - lB;
    float lenX = 1.0 / max(max(abs(dc), abs(cb)), 1e-5);
    float dirX = lD - lB;
    dir.x += dirX * w;
    lenX = clamp(abs(dirX) * lenX, 0.0, 1.0);
    len += lenX * lenX * w;

    float ec = lE - lC;
    float ca = lC - lA;
    float lenY = 1.0 / max(max(abs(ec), abs(ca)), 1e-5);
    float dirY = lE - lA;
    dir.y += dirY * w;
    lenY = clamp(abs(dirY) * lenY, 0.0, 1.0);
    len += lenY * lenY * w;
}

void easuTap(inout vec3 color, inout float weight, vec2 offset, vec2 dir, vec2 len, float lobe, float clip, vec3 c)
{
    vec2 v = vec2(offset.x * dir.x + offset.y * dir.y, offset.x * (-dir.y) + offset.y * dir.x) * len;
    float d2 = min(dot(v, v), clip);
    float wB = 0.4 * d2 - 1.0;
    float wA = lobe * d2 - 1.0;
    wB *= wB;
    wA *= wA;
    wB = 1.5625 * wB - 0.5625;
    float w = wB * wA;
    color += c * w;
    weight += w;
}

vec4 sampleEasu(sampler2D tex, vec2 coord, vec2 size)
{
    vec2 position = coord * size - 0.5;
    vec2 base = floor(position);
    vec2 pp = position - base;
    //   b c
    // e f g h
    // i j k l
    //   n o
#define EASU_FETCH(x, y) texture(tex, (base + vec2(float(x) + 0.5, float(y) + 0.5)) / size).rgb
    vec3 b = EASU_FETCH(0, -1);
    vec3 c = EASU_FETCH(1, -1);
    vec3 e = EASU_FETCH(-1, 0);
    vec3 f = EASU_FETCH(0, 0);
    vec3 g = EASU_FETCH(1, 0);
    vec3 h = EASU_FETCH(2, 0);
    vec3 i = EASU_FETCH(-1, 1);
    vec3 j = EASU_FETCH(0, 1);
    vec3 k = EASU_FETCH(1, 1);
    vec3 l = EASU_FETCH(2, 1);
    vec3 n = EASU_FETCH(0, 2);
    vec3 o = EASU_FETCH(1, 2);
#undef EASU_FETCH
    float bL = easuLuma(b), cL = easuLuma(c), eL = easuLuma(e), fL = easuLuma(f);
    float gL = easuLuma(g), hL = easuLuma(h), iL = easuLuma(i), jL = easuLuma(j);
    float kL = easuLuma(k), lL = easuLuma(l), nL = easuLuma(n), oL = easuLuma(o);

    // Direction and strength of the edge, weighted like a bilinear sample.
    vec2 dir = vec2(0.0);
    float len = 0.0;
    easuSet(dir, len, (1.0 - pp.x) * (1.0 - pp.y), bL, eL, fL, gL, jL);
    easuSet(dir, len, pp.x * (1.0 - pp.y), cL, fL, gL, hL, kL);
    easuSet(dir, len, (1.0 - pp.x) * pp.y, fL, iL, jL, kL, nL);
    easuSet(dir, len, pp.x * pp.y, gL, jL, kL, lL, oL);

    float dirR = dot(dir, dir);
    if (dirR < 1.0 / 32768.0) {
        dir = vec2(1.0, 0.0);
    } else {
        dir *= inversesqrt(dirR);
    }
    len = len * 0.5;
    len *= len;
    float stretch = dot(dir, dir) / max(abs(dir.x), abs(dir.y));
    vec2 len2 = vec2(1.0 + (stretch - 1.0) * len, 1.0 - 0.5 * len);
    float lobe = 0.5 + ((0.25 - 0.04) - 0.5) * len;
    float clip = 1.0 / lobe;

    vec3 color = vec3(0.0);
    float weight = 0.0;
    easuTap(color, weight, vec2(0.0, -1.0) - pp, dir, len2, lobe, clip, b);
    easuTap(color, weight, vec2(1.0, -1.0) - pp, dir, len2, lobe, clip, c);
    easuTap(color, weight, vec2(-1.0, 1.0) - pp, dir, len2, lobe, clip, i);
    easuTap(color, weight, vec2(0.0, 1.0) - pp, dir, len2, lobe, clip, j);
    easuTap(color, weight, vec2(0.0, 0.0) - pp, dir, len2, lobe, clip, f);
    easuTap(color, weight, vec2(-1.0, 0.0) - pp, dir, len2, lobe, clip, e);
    easuTap(color, weight, vec2(1.0, 1.0) - pp, dir, len2, lobe, clip, k);
    easuTap(color, weight, vec2(2.0, 1.0) - pp, dir, len2, lobe, clip, l);
    easuTap(color, weight, vec2(2.0, 0.0) - pp, dir, len2, lobe, clip, h);
    easuTap(color, weight, vec2(1.0, 0.0) - pp, dir, len2, lobe, clip, g);
    easuTap(color, weight, vec2(1.0, 2.0) - pp, dir, len2, lobe, clip, o);
    easuTap(color, weight, vec2(0.0, 2.0) - pp, dir, len2, lobe, clip, n);

    // The result may not leave the range of the four nearest texels.
    vec3 low = min(min(f, g), min(j, k));
    vec3 high = max(max(f, g), max(j, k));
    return vec4(min(high, max(low, color / weight)), 1.0);
}

// Catmull-Rom filtering with nine bilinear taps.
vec4 sampleTex(sampler2D tex, vec2 coord, vec2 size)
{
    if (resizer == 0) {
        return texture(tex, coord);
    }
    if (resizer == 2) {
        return sampleEasu(tex, coord, size);
    }
    vec2 samplePos = coord * size;
    vec2 texPos1 = floor(samplePos - 0.5) + 0.5;
    vec2 f = samplePos - texPos1;
    vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
    vec2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
    vec2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
    vec2 w3 = f * f * (-0.5 + 0.5 * f);
    vec2 w12 = w1 + w2;
    vec2 texPos0 = (texPos1 - 1.0) / size;
    vec2 texPos3 = (texPos1 + 2.0) / size;
    vec2 texPos12 = (texPos1 + w2 / w12) / size;
    vec4 result = vec4(0.0);
    result += texture(tex, vec2(texPos0.x, texPos0.y)) * w0.x * w0.y;
    result += texture(tex, vec2(texPos12.x, texPos0.y)) * w12.x * w0.y;
    result += texture(tex, vec2(texPos3.x, texPos0.y)) * w3.x * w0.y;
    result += texture(tex, vec2(texPos0.x, texPos12.y)) * w0.x * w12.y;
    result += texture(tex, vec2(texPos12.x, texPos12.y)) * w12.x * w12.y;
    result += texture(tex, vec2(texPos3.x, texPos12.y)) * w3.x * w12.y;
    result += texture(tex, vec2(texPos0.x, texPos3.y)) * w0.x * w3.y;
    result += texture(tex, vec2(texPos12.x, texPos3.y)) * w12.x * w3.y;
    result += texture(tex, vec2(texPos3.x, texPos3.y)) * w3.x * w3.y;
    return result;
}
)";

    const char* kVideoFragmentShader = R"(
uniform sampler2D tex0;
uniform sampler2D tex1;
uniform sampler2D tex2;
uniform int planeLayout; // 0: planar YUV, 1: semi-planar YUV, 2: RGBA
uniform int transfer;    // 0: SDR, 1: PQ, 2: HLG, 3: SDR with BT.2020 primaries
uniform vec3 yuvScale;
uniform vec3 yuvOffset;
uniform mat3 colorMatrix;
uniform vec2 texSize0;
uniform vec2 texSize1;
uniform mat3 adjustMatrix;  // brightness / contrast / hue / saturation
uniform vec3 adjustOffset;
uniform vec2 outputRange;   // scale and offset of the output levels

const mat3 bt2020ToBt709 = mat3( 1.6605, -0.1246, -0.0182,
                                -0.5876,  1.1329, -0.1006,
                                -0.0728, -0.0083,  1.1187);

vec3 pqToLinear(vec3 c)
{
    const float m1 = 0.1593017578125;
    const float m2 = 78.84375;
    const float c1 = 0.8359375;
    const float c2 = 18.8515625;
    const float c3 = 18.6875;
    vec3 p = pow(max(c, 0.0), vec3(1.0 / m2));
    return pow(max(p - c1, 0.0) / (c2 - c3 * p), vec3(1.0 / m1));
}

float hlgToLinear(float x)
{
    const float a = 0.17883277;
    const float b = 0.28466892;
    const float c = 0.55991073;
    return x <= 0.5 ? x * x / 3.0 : (exp((x - c) / a) + b) / 12.0;
}

// Maps HDR luminance (1.0 = SDR reference white) into the SDR range.
vec3 toneMap(vec3 rgb, float peak)
{
    float l = max(max(rgb.r, rgb.g), max(rgb.b, 1e-6));
    float mapped = l * (1.0 + l / (peak * peak)) / (1.0 + l);
    return rgb * (mapped / l);
}

void main()
{
    vec3 rgb;
    if (planeLayout == 2) {
        rgb = sampleTex(tex0, uv, texSize0).rgb;
    } else {
        vec3 yuv;
        yuv.x = sampleTex(tex0, uv, texSize0).r;
        if (planeLayout == 0) {
            yuv.y = sampleTex(tex1, uv, texSize1).r;
            yuv.z = sampleTex(tex2, uv, texSize1).r;
        } else {
            yuv.yz = sampleTex(tex1, uv, texSize1).rg;
        }
        rgb = colorMatrix * (yuv * yuvScale - yuvOffset);
    }

    if (transfer == 1) {
        rgb = pqToLinear(rgb) * (10000.0 / 203.0);
        rgb = toneMap(rgb, 1000.0 / 203.0);
        rgb = pow(clamp(bt2020ToBt709 * rgb, 0.0, 1.0), vec3(1.0 / 2.2));
    } else if (transfer == 2) {
        rgb = vec3(hlgToLinear(rgb.r), hlgToLinear(rgb.g), hlgToLinear(rgb.b));
        float luma = dot(rgb, vec3(0.2627, 0.6780, 0.0593));
        rgb *= pow(max(luma, 1e-6), 0.2) * (1000.0 / 203.0);
        rgb = toneMap(rgb, 1000.0 / 203.0);
        rgb = pow(clamp(bt2020ToBt709 * rgb, 0.0, 1.0), vec3(1.0 / 2.2));
    } else if (transfer == 3) {
        rgb = pow(clamp(rgb, 0.0, 1.0), vec3(2.4));
        rgb = pow(clamp(bt2020ToBt709 * rgb, 0.0, 1.0), vec3(1.0 / 2.4));
    }
    rgb = clamp(adjustMatrix * clamp(rgb, 0.0, 1.0) + adjustOffset, 0.0, 1.0);
    fragColor = vec4(rgb * outputRange.x + outputRange.y, 1.0);
}
)";

    // Scales the output of the shader chain to its place on the screen.
    const char* kScaleFragmentShader = R"(
uniform sampler2D tex0;
uniform vec2 texSize0;
uniform vec2 outputRange;
void main()
{
    vec3 rgb = clamp(sampleTex(tex0, uv, texSize0).rgb, 0.0, 1.0);
    fragColor = vec4(rgb * outputRange.x + outputRange.y, 1.0);
}
)";

    // Wrapped around the code of a user shader.
    const char* kShaderPrefix = R"(
in vec2 uv;
out vec4 fragColor;
uniform sampler2D s0;
uniform vec4 p0;
uniform vec4 p1;
#line 1
)";
    const char* kShaderSuffix = R"(
void main()
{
    fragColor = process(uv);
}
)";

    const char* kOverlayFragmentShader = R"(
in vec2 uv;
out vec4 fragColor;
uniform sampler2D tex0;
void main()
{
    fragColor = texture(tex0, uv);
}
)";
}

using MediaUtils::frameToImage;

VideoWidget::VideoWidget(QWidget* parent)
    : QOpenGLWidget(parent)
{
    setMouseTracking(true);
    setMinimumSize(160, 90);
    setFocusPolicy(Qt::NoFocus);

    m_osdTimer.setSingleShot(true);
    connect(&m_osdTimer, &QTimer::timeout, this, [this] {
        m_osdText.clear();
        update();
    });
}

VideoWidget::~VideoWidget()
{
    if (m_glReady) {
        makeCurrent();
        releaseGl();
        doneCurrent();
    }
    av_frame_free(&m_frame);
}

void VideoWidget::setLogo(const QImage& logo)
{
    m_logo = logo.convertToFormat(QImage::Format_RGBA8888_Premultiplied);
    m_logoDirty = true;
    update();
}

void VideoWidget::presentFrame(AVFrame* frame, double pts, double sar, int rotation)
{
    av_frame_free(&m_frame);
    m_frame = frame;
    m_framePts = pts;
    m_sar = sar > 0.0 ? sar : 1.0;
    // Frames enlarged by the neural upscaler say by how much, so that the
    // zoom modes and the subtitles keep using the size of the video.
    m_frameScale = 1.0;
    if (const AVDictionaryEntry* entry = av_dict_get(frame->metadata, "mpc-hc-scale", nullptr, 0)) {
        m_frameScale = std::clamp(atof(entry->value), 1.0, 8.0);
    }
    m_rotation = rotation;
    m_frameDirty = true;
    update();
}

void VideoWidget::clearFrame()
{
    av_frame_free(&m_frame);
    m_frameDirty = false;
    m_texturesValid = false;
    m_subVisible = false;
    update();
}

void VideoWidget::setFrameMode(FrameMode mode)
{
    m_frameMode = mode;
    update();
}

void VideoWidget::setAspectOverride(double ratio)
{
    m_aspectOverride = ratio;
    update();
}

void VideoWidget::adjustZoom(double dx, double dy)
{
    m_zoomX = std::clamp(m_zoomX * dx, 0.2, 5.0);
    m_zoomY = std::clamp(m_zoomY * dy, 0.2, 5.0);
    update();
}

void VideoWidget::adjustPosition(double dx, double dy)
{
    m_posX = std::clamp(m_posX + dx, -1.0, 1.0);
    m_posY = std::clamp(m_posY + dy, -1.0, 1.0);
    update();
}

void VideoWidget::resetPanScan()
{
    m_zoomX = m_zoomY = 1.0;
    m_posX = m_posY = 0.0;
    m_userRotation = 0;
    update();
}

void VideoWidget::rotateBy(int degrees)
{
    m_userRotation = ((m_userRotation + degrees) % 360 + 360) % 360;
    update();
}

void VideoWidget::setColorControls(int brightness, int contrast, int hue, int saturation)
{
    m_brightness = std::clamp(brightness, -100, 100);
    m_contrast = std::clamp(contrast, -100, 100);
    m_hue = std::clamp(hue, -180, 180);
    m_saturation = std::clamp(saturation, -100, 100);
    update();
}

void VideoWidget::setResizer(int resizer)
{
    m_resizer = std::clamp(resizer, 0, 2);
    update();
}

void VideoWidget::setLimitedOutput(bool limited)
{
    m_limitedOutput = limited;
    update();
}

void VideoWidget::setShaders(const QList<ShaderSource>& preResize, const QList<ShaderSource>& postResize)
{
    // The programs are built in paintGL(), where the context is current.
    const auto assign = [this](QList<ShaderPass>& passes, const QList<ShaderSource>& sources) {
        if (m_glReady && !passes.isEmpty()) {
            makeCurrent();
            for (ShaderPass& pass : passes) {
                delete pass.program;
            }
            doneCurrent();
        }
        passes.clear();
        for (const ShaderSource& source : sources) {
            ShaderPass pass;
            pass.name = source.name;
            pass.code = source.code;
            passes.append(pass);
        }
    };
    assign(m_preShaders, preResize);
    assign(m_postShaders, postResize);
    m_shadersDirty = true;
    if (!m_glReady) {
        m_shaderLog.clear();
    }
    update();
}

void VideoWidget::setShadersEnabled(bool preResize, bool postResize)
{
    m_preEnabled = preResize;
    m_postEnabled = postResize;
    update();
}

void VideoWidget::showOsd(const QString& text, int durationMs)
{
    if (!m_osdEnabled) {
        return;
    }
    m_osdText = text;
    m_osdDirty = true;
    m_osdTimer.start(durationMs);
    update();
}

double VideoWidget::pictureAspect() const
{
    if (!m_frame || m_frame->height <= 0) {
        return 16.0 / 9.0;
    }
    if (m_aspectOverride > 0.0) {
        return m_aspectOverride;
    }
    double aspect = double(m_frame->width) / m_frame->height;
    if (m_aspectOverride == 0.0) {
        aspect *= m_sar;
    }
    if (rotation() == 90 || rotation() == 270) {
        aspect = 1.0 / aspect;
    }
    return aspect;
}

QSize VideoWidget::displaySize() const
{
    if (!m_frame) {
        return QSize();
    }
    const bool rotated = rotation() == 90 || rotation() == 270;
    const int height = int(std::lround((rotated ? m_frame->width : m_frame->height) / m_frameScale));
    const int width = int(std::lround(height * pictureAspect()));
    return QSize(std::max(width, 1), std::max(height, 1));
}

QImage VideoWidget::currentImage()
{
    if (!m_frame) {
        return QImage();
    }
    const bool rotated = rotation() == 90 || rotation() == 270;
    QSize size = displaySize();
    if (rotated) {
        size.transpose();
    }
    QImage image = processImage(frameToImage(m_frame), size);
    if (rotation() != 0 && !image.isNull()) {
        QTransform transform;
        transform.rotate(rotation());
        image = image.transformed(transform);
    }
    return image;
}

QImage VideoWidget::processImage(const QImage& image, QSize targetSize)
{
    if (image.isNull() || targetSize.isEmpty()) {
        return QImage();
    }
    const auto plain = [&] {
        return image.size() == targetSize ? image
               : image.scaled(targetSize, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    };
    if (!m_glReady || !isValid()) {
        return plain();
    }
    makeCurrent();
    if (m_shadersDirty) {
        compileShaders();
    }
    const auto active = [](const QList<ShaderPass>& passes, bool enabled) {
        return enabled && std::any_of(passes.begin(), passes.end(), [](const ShaderPass & pass) { return pass.program != nullptr; });
    };
    const bool pre = active(m_preShaders, m_preEnabled);
    const bool post = active(m_postShaders, m_postEnabled);
    const QSize limit(m_maxTextureSize, m_maxTextureSize);
    if ((!pre && !post) || image.width() > limit.width() || image.height() > limit.height()
            || targetSize.width() > limit.width() || targetSize.height() > limit.height()) {
        doneCurrent();
        return plain();
    }

    const QImage rgba = image.convertToFormat(QImage::Format_RGBA8888);
    Target source;
    source.width = rgba.width();
    source.height = rgba.height();
    glGenTextures(1, &source.texture);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, source.texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, int(rgba.bytesPerLine() / 4));
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, rgba.width(), rgba.height(), 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.constBits());
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);

    QImage result;
    glDisable(GL_BLEND);
    glBindVertexArray(m_vao);
    const Target* current = &source;
    if (pre) {
        current = runShaders(m_preShaders, current, &m_targets[0]);
    }
    if (ensureTarget(m_targets[2], targetSize.width(), targetSize.height())) {
        bindTarget(m_targets[2]);
        drawScaled(*current, m_resizer == 2 && targetSize.width() <= current->width ? 1 : m_resizer, false, false);
        current = &m_targets[2];
        if (post) {
            current = runShaders(m_postShaders, current, &m_targets[2]);
        }
        result = QImage(targetSize, QImage::Format_RGBA8888);
        glBindFramebuffer(GL_FRAMEBUFFER, current->fbo);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(0, 0, targetSize.width(), targetSize.height(), GL_RGBA, GL_UNSIGNED_BYTE, result.bits());
        // The shaders do not have to keep the alpha channel intact.
        result = result.convertToFormat(QImage::Format_RGBX8888).convertToFormat(QImage::Format_RGB32);
    }
    glBindVertexArray(0);
    glBindFramebuffer(GL_FRAMEBUFFER, defaultFramebufferObject());
    glDeleteTextures(1, &source.texture);
    doneCurrent();
    return result.isNull() ? plain() : result;
}

// Rectangle (in device pixels, origin top-left) the picture is drawn into.
QRectF VideoWidget::videoRect() const
{
    const double dpr = devicePixelRatioF();
    const double windowW = width() * dpr;
    const double windowH = height() * dpr;
    const double aspect = pictureAspect();

    double w = windowW;
    double h = windowH;
    const QSize natural = displaySize();

    switch (m_frameMode) {
        case Half:
            w = natural.width() * 0.5;
            h = natural.height() * 0.5;
            break;
        case Normal:
            w = natural.width();
            h = natural.height();
            break;
        case Double:
            w = natural.width() * 2.0;
            h = natural.height() * 2.0;
            break;
        case Stretch:
            break;
        default: {
            const double insideW = std::min(windowW, windowH * aspect);
            const double outsideW = std::max(windowW, windowH * aspect);
            double factor = 0.0;
            if (m_frameMode == Zoom1) {
                factor = 1.0 / 3.0;
            } else if (m_frameMode == Zoom2) {
                factor = 2.0 / 3.0;
            } else if (m_frameMode == FromOutside) {
                factor = 1.0;
            }
            w = insideW + (outsideW - insideW) * factor;
            h = w / aspect;
            break;
        }
    }

    w *= m_zoomX;
    h *= m_zoomY;
    const double x = (windowW - w) * 0.5 + m_posX * windowW * 0.5;
    const double y = (windowH - h) * 0.5 + m_posY * windowH * 0.5;
    return QRectF(std::round(x), std::round(y), std::round(w), std::round(h));
}

void VideoWidget::initializeGL()
{
    initializeOpenGLFunctions();
    connect(context(), &QOpenGLContext::aboutToBeDestroyed, this, [this] {
        makeCurrent();
        releaseGl();
        doneCurrent();
    });

    m_isGles = context()->isOpenGLES();
    const QByteArray header = m_isGles ? QByteArray("#version 300 es\nprecision highp float;\n")
                              : QByteArray("#version 330 core\n");

    m_videoProgram = new QOpenGLShaderProgram;
    m_videoProgram->addShaderFromSourceCode(QOpenGLShader::Vertex, header + kVertexShader);
    const QList<QByteArray> fragments = builtinFragmentShaders(m_isGles);
    m_videoProgram->addShaderFromSourceCode(QOpenGLShader::Fragment, fragments[0]);
    m_videoProgram->bindAttributeLocation("position", 0);
    m_videoProgram->link();

    m_scaleProgram = new QOpenGLShaderProgram;
    m_scaleProgram->addShaderFromSourceCode(QOpenGLShader::Vertex, header + kVertexShader);
    m_scaleProgram->addShaderFromSourceCode(QOpenGLShader::Fragment, fragments[1]);
    m_scaleProgram->bindAttributeLocation("position", 0);
    m_scaleProgram->link();

    m_overlayProgram = new QOpenGLShaderProgram;
    m_overlayProgram->addShaderFromSourceCode(QOpenGLShader::Vertex, header + kVertexShader);
    m_overlayProgram->addShaderFromSourceCode(QOpenGLShader::Fragment, fragments[2]);
    m_overlayProgram->bindAttributeLocation("position", 0);
    m_overlayProgram->link();

    static const GLfloat quad[] = { 0, 0, 1, 0, 0, 1, 1, 1 };
    glGenVertexArrays(1, &m_vao);
    glBindVertexArray(m_vao);
    glGenBuffers(1, &m_vbo);
    glBindBuffer(GL_ARRAY_BUFFER, m_vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(quad), quad, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    // Half float targets keep the precision of 10 bit video in the shader
    // chain; OpenGL ES 3.0 cannot render into them without an extension.
    m_floatTargets = !m_isGles;
    GLint maxSize = 4096;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxSize);
    m_maxTextureSize = std::clamp(int(maxSize), 1024, 8192);
    m_shaderClock.start();

    m_glReady = true;
    m_texturesValid = false;
    m_frameDirty = m_frame != nullptr;
    m_shadersDirty = true;
}

void VideoWidget::releaseGl()
{
    if (!m_glReady) {
        return;
    }
    for (Plane& plane : m_planes) {
        if (plane.texture) {
            glDeleteTextures(1, &plane.texture);
        }
        plane = Plane();
    }
    for (Overlay* overlay : { &m_subOverlay, &m_logoOverlay, &m_osdOverlay }) {
        if (overlay->texture) {
            glDeleteTextures(1, &overlay->texture);
        }
        *overlay = Overlay();
    }
    for (Target& target : m_targets) {
        if (target.fbo) {
            glDeleteFramebuffers(1, &target.fbo);
        }
        if (target.texture) {
            glDeleteTextures(1, &target.texture);
        }
        target = Target();
    }
    for (QList<ShaderPass>* passes : { &m_preShaders, &m_postShaders }) {
        for (ShaderPass& pass : *passes) {
            delete pass.program;
            pass.program = nullptr;
        }
    }
    m_shadersDirty = true;
    delete m_scaleProgram;
    m_scaleProgram = nullptr;
    m_logoDirty = true;
    m_osdDirty = true;
    if (m_vbo) {
        glDeleteBuffers(1, &m_vbo);
        m_vbo = 0;
    }
    if (m_vao) {
        glDeleteVertexArrays(1, &m_vao);
        m_vao = 0;
    }
    delete m_videoProgram;
    m_videoProgram = nullptr;
    delete m_overlayProgram;
    m_overlayProgram = nullptr;
    m_glReady = false;
    m_texturesValid = false;
}

void VideoWidget::uploadPlane(int index, const uchar* data, int linesize, int width, int height,
                              GLenum internalFormat, GLenum format, GLenum type, int bytesPerPixel)
{
    Plane& plane = m_planes[index];
    glActiveTexture(GL_TEXTURE0 + index);
    if (!plane.texture) {
        glGenTextures(1, &plane.texture);
        glBindTexture(GL_TEXTURE_2D, plane.texture);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    } else {
        glBindTexture(GL_TEXTURE_2D, plane.texture);
    }
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, linesize / bytesPerPixel);
    if (plane.width != width || plane.height != height || plane.internalFormat != internalFormat) {
        glTexImage2D(GL_TEXTURE_2D, 0, GLint(internalFormat), width, height, 0, format, type, data);
        plane.width = width;
        plane.height = height;
        plane.internalFormat = internalFormat;
    } else {
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height, format, type, data);
    }
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
}

// Uploads m_frame and derives the shader parameters from its properties.
bool VideoWidget::uploadFrame()
{
    const AVFrame* frame = m_frame;
    const AVPixFmtDescriptor* desc = av_pix_fmt_desc_get(AVPixelFormat(frame->format));
    if (!desc) {
        return false;
    }

    bool direct = false;
    bool semiPlanar = false;
    const int depth = desc->comp[0].depth;
    const int shift = desc->comp[0].shift;

    const uint64_t unsupportedFlags = AV_PIX_FMT_FLAG_RGB | AV_PIX_FMT_FLAG_PAL | AV_PIX_FMT_FLAG_BITSTREAM
                                      | AV_PIX_FMT_FLAG_HWACCEL | AV_PIX_FMT_FLAG_BE | AV_PIX_FMT_FLAG_ALPHA
                                      | AV_PIX_FMT_FLAG_FLOAT | AV_PIX_FMT_FLAG_BAYER;
    if (!(desc->flags & unsupportedFlags) && desc->nb_components == 3 && depth >= 8 && depth <= 16
            && (depth == 8 || !m_isGles) && frame->linesize[0] > 0
            && frame->colorspace != AVCOL_SPC_RGB && frame->colorspace != AVCOL_SPC_YCGCO) {
        const int planes = av_pix_fmt_count_planes(AVPixelFormat(frame->format));
        if (planes == 3 && desc->comp[0].plane == 0 && desc->comp[1].plane == 1 && desc->comp[2].plane == 2
                && desc->comp[0].step == (depth > 8 ? 2 : 1)) {
            direct = true;
        } else if (planes == 2 && desc->comp[1].plane == 1 && desc->comp[2].plane == 1
                   && desc->comp[1].offset == 0 && desc->comp[1].step == (depth > 8 ? 4 : 2)) {
            direct = true;
            semiPlanar = true;
        }
    }

    if (!direct) {
        // Uncommon format: let swscale produce RGBA.
        const QImage image = frameToImage(frame);
        if (image.isNull()) {
            return false;
        }
        uploadPlane(0, image.constBits(), int(image.bytesPerLine()), image.width(), image.height(),
                    GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, 4);
        m_layout = 2;
        m_transfer = 0;
        return true;
    }

    const bool wide = depth > 8;
    const int bytes = wide ? 2 : 1;
    const GLenum type = wide ? GL_UNSIGNED_SHORT : GL_UNSIGNED_BYTE;
    const int chromaW = AV_CEIL_RSHIFT(frame->width, desc->log2_chroma_w);
    const int chromaH = AV_CEIL_RSHIFT(frame->height, desc->log2_chroma_h);

    uploadPlane(0, frame->data[0], frame->linesize[0], frame->width, frame->height,
                wide ? GL_R16 : GL_R8, GL_RED, type, bytes);
    if (semiPlanar) {
        uploadPlane(1, frame->data[1], frame->linesize[1], chromaW, chromaH,
                    wide ? GL_RG16 : GL_RG8, GL_RG, type, bytes * 2);
    } else {
        uploadPlane(1, frame->data[1], frame->linesize[1], chromaW, chromaH, wide ? GL_R16 : GL_R8, GL_RED, type, bytes);
        uploadPlane(2, frame->data[2], frame->linesize[2], chromaW, chromaH, wide ? GL_R16 : GL_R8, GL_RED, type, bytes);
    }
    m_layout = semiPlanar ? 1 : 0;

    // Normalized texture value -> code value in [0, 1]
    const double maxCode = double((1 << depth) - 1);
    const double texScale = wide ? 65535.0 / (maxCode * double(1 << shift)) : 1.0;

    const bool fullRange = frame->color_range == AVCOL_RANGE_JPEG
                           || frame->format == AV_PIX_FMT_YUVJ420P || frame->format == AV_PIX_FMT_YUVJ422P
                           || frame->format == AV_PIX_FMT_YUVJ444P;
    const double unit = double(1 << (depth - 8));
    double lumaScale = 1.0, lumaOffset = 0.0, chromaScale = 1.0;
    const double chromaOffset = 128.0 * unit / maxCode;
    if (!fullRange) {
        lumaScale = maxCode / (219.0 * unit);
        lumaOffset = 16.0 * unit / maxCode;
        chromaScale = maxCode / (224.0 * unit);
    }
    m_yuvScale[0] = float(texScale * lumaScale);
    m_yuvScale[1] = m_yuvScale[2] = float(texScale * chromaScale);
    m_yuvOffset[0] = float(lumaOffset * lumaScale);
    m_yuvOffset[1] = m_yuvOffset[2] = float(chromaOffset * chromaScale);

    // YCbCr -> RGB coefficients
    double kr = 0.299, kb = 0.114; // BT.601
    AVColorSpace colorspace = frame->colorspace;
    if (colorspace == AVCOL_SPC_UNSPECIFIED) {
        colorspace = frame->height >= 720 || frame->width >= 1280 ? AVCOL_SPC_BT709 : AVCOL_SPC_SMPTE170M;
    }
    if (colorspace == AVCOL_SPC_BT709) {
        kr = 0.2126;
        kb = 0.0722;
    } else if (colorspace == AVCOL_SPC_BT2020_NCL || colorspace == AVCOL_SPC_BT2020_CL) {
        kr = 0.2627;
        kb = 0.0593;
    } else if (colorspace == AVCOL_SPC_SMPTE240M) {
        kr = 0.212;
        kb = 0.087;
    }
    const double kg = 1.0 - kr - kb;
    // Column-major 3x3 matrix
    const double matrix[9] = {
        1.0, 1.0, 1.0,
        0.0, -2.0 * kb * (1.0 - kb) / kg, 2.0 * (1.0 - kb),
        2.0 * (1.0 - kr), -2.0 * kr * (1.0 - kr) / kg, 0.0
    };
    for (int i = 0; i < 9; i++) {
        m_colorMatrix[i] = float(matrix[i]);
    }

    if (frame->color_trc == AVCOL_TRC_SMPTE2084) {
        m_transfer = 1;
    } else if (frame->color_trc == AVCOL_TRC_ARIB_STD_B67) {
        m_transfer = 2;
    } else if (frame->color_primaries == AVCOL_PRI_BT2020) {
        m_transfer = 3;
    } else {
        m_transfer = 0;
    }
    return true;
}

// Binds the conversion program with everything that depends on the frame
// and on the picture controls.
void VideoWidget::setVideoUniforms()
{
    m_videoProgram->bind();
    for (int i = 0; i < 3; i++) {
        glActiveTexture(GL_TEXTURE0 + i);
        glBindTexture(GL_TEXTURE_2D, m_planes[i].texture ? m_planes[i].texture : m_planes[0].texture);
    }
    m_videoProgram->setUniformValue("tex0", 0);
    m_videoProgram->setUniformValue("tex1", 1);
    m_videoProgram->setUniformValue("tex2", 2);
    m_videoProgram->setUniformValue("planeLayout", m_layout);
    m_videoProgram->setUniformValue("transfer", m_transfer);
    m_videoProgram->setUniformValue("yuvScale", m_yuvScale[0], m_yuvScale[1], m_yuvScale[2]);
    m_videoProgram->setUniformValue("yuvOffset", m_yuvOffset[0], m_yuvOffset[1], m_yuvOffset[2]);
    glUniformMatrix3fv(m_videoProgram->uniformLocation("colorMatrix"), 1, GL_FALSE, m_colorMatrix);
    m_videoProgram->setUniformValue("texSize0", float(m_planes[0].width), float(m_planes[0].height));
    const Plane& chroma = m_planes[1].texture ? m_planes[1] : m_planes[0];
    m_videoProgram->setUniformValue("texSize1", float(chroma.width), float(chroma.height));

    // Picture controls: hue rotation and saturation around the luma axis,
    // then contrast (pivot at mid gray) and brightness.
    {
        const double contrast = 1.0 + m_contrast / 100.0;
        const double saturation = 1.0 + m_saturation / 100.0;
        const double angle = m_hue * M_PI / 180.0;
        const double c = std::cos(angle) * saturation;
        const double s = std::sin(angle) * saturation;
        const double lr = 0.213, lg = 0.715, lb = 0.072;
        const double rows[3][3] = {
            { lr + c * (1 - lr) - s * lr, lg - c * lg - s * lg, lb - c * lb + s * (1 - lb) },
            { lr - c * lr + s * 0.143, lg + c * (1 - lg) + s * 0.140, lb - c * lb - s * 0.283 },
            { lr - c * lr - s * (1 - lr), lg - c * lg + s * lg, lb + c * (1 - lb) + s * lb }
        };
        float matrix[9];
        for (int row = 0; row < 3; row++) {
            for (int column = 0; column < 3; column++) {
                matrix[column * 3 + row] = float(rows[row][column] * contrast);
            }
        }
        const float offset = float(0.5 * (1.0 - contrast) + m_brightness / 200.0);
        glUniformMatrix3fv(m_videoProgram->uniformLocation("adjustMatrix"), 1, GL_FALSE, matrix);
        m_videoProgram->setUniformValue("adjustOffset", offset, offset, offset);
    }
}

namespace
{
    // Rows of the 2x2 matrix mapping screen to texture coordinates
    void setRotation(QOpenGLShaderProgram* program, int angle)
    {
        float texRot[4] = { 1, 0, 0, 1 };
        if (angle == 90) {
            texRot[0] = 0; texRot[1] = 1; texRot[2] = -1; texRot[3] = 0;
        } else if (angle == 180) {
            texRot[0] = -1; texRot[3] = -1;
        } else if (angle == 270) {
            texRot[0] = 0; texRot[1] = -1; texRot[2] = 1; texRot[3] = 0;
        }
        program->setUniformValue("texRotation", texRot[0], texRot[1], texRot[2], texRot[3]);
    }
}

void VideoWidget::drawVideo(const QRectF& rect)
{
    if (drawVideoShaded(rect)) {
        return;
    }
    const double dpr = devicePixelRatioF();
    const int windowH = int(height() * dpr);
    glViewport(int(rect.x()), windowH - int(rect.y()) - int(rect.height()), int(rect.width()), int(rect.height()));

    setVideoUniforms();
    m_videoProgram->setUniformValue("resizer", std::min(m_resizer, 1));
    if (m_limitedOutput) {
        m_videoProgram->setUniformValue("outputRange", 219.0f / 255.0f, 16.0f / 255.0f);
    } else {
        m_videoProgram->setUniformValue("outputRange", 1.0f, 0.0f);
    }
    setRotation(m_videoProgram, rotation());
    m_videoProgram->setUniformValue("flipY", 1.0f);

    glBindVertexArray(m_vao);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glBindVertexArray(0);
    m_videoProgram->release();
}

QList<QByteArray> VideoWidget::builtinFragmentShaders(bool gles)
{
    const QByteArray header = gles ? QByteArray("#version 300 es\nprecision highp float;\n")
                              : QByteArray("#version 330 core\n");
    return { header + kSampleFunction + kVideoFragmentShader, header + kSampleFunction + kScaleFragmentShader,
             header + kOverlayFragmentShader };
}

QByteArray VideoWidget::shaderSource(const QString& code, bool gles)
{
    const QByteArray header = gles ? QByteArray("#version 300 es\nprecision highp float;\n")
                              : QByteArray("#version 330 core\n");
    return header + kShaderPrefix + code.toUtf8() + kShaderSuffix;
}

// Builds the programs of the selected shaders and collects the errors.
void VideoWidget::compileShaders()
{
    const QByteArray header = m_isGles ? QByteArray("#version 300 es\nprecision highp float;\n")
                              : QByteArray("#version 330 core\n");
    QStringList errors;
    for (QList<ShaderPass>* passes : { &m_preShaders, &m_postShaders }) {
        for (ShaderPass& pass : *passes) {
            if (pass.program) {
                continue;
            }
            auto* program = new QOpenGLShaderProgram;
            const bool ok = program->addShaderFromSourceCode(QOpenGLShader::Vertex, header + kVertexShader)
                            && program->addShaderFromSourceCode(QOpenGLShader::Fragment,
                                                                shaderSource(pass.code, m_isGles));
            program->bindAttributeLocation("position", 0);
            if (ok && program->link()) {
                pass.program = program;
            } else {
                errors << pass.name + QStringLiteral(":\n") + program->log().trimmed();
                delete program;
            }
        }
    }
    m_shadersDirty = false;
    m_shaderLog = errors.join(QStringLiteral("\n\n"));
    if (!m_shaderLog.isEmpty()) {
        qWarning("Pixel shaders failed to compile:\n%s", qPrintable(m_shaderLog));
    }
    // Reported from the event loop: the receiver may want to repaint.
    const QString log = m_shaderLog;
    QMetaObject::invokeMethod(this, [this, log] { emit shadersCompiled(log); }, Qt::QueuedConnection);
}

bool VideoWidget::ensureTarget(Target& target, int width, int height)
{
    if (target.fbo && target.width == width && target.height == height) {
        return true;
    }
    if (!target.texture) {
        glGenTextures(1, &target.texture);
    }
    if (!target.fbo) {
        glGenFramebuffers(1, &target.fbo);
    }
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, target.texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindFramebuffer(GL_FRAMEBUFFER, target.fbo);
    for (int attempt = 0; attempt < 2; attempt++) {
        if (m_floatTargets) {
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, width, height, 0, GL_RGBA, GL_FLOAT, nullptr);
        } else {
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        }
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, target.texture, 0);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE) {
            target.width = width;
            target.height = height;
            return true;
        }
        if (!m_floatTargets) {
            break;
        }
        m_floatTargets = false;
    }
    target.width = target.height = 0;
    return false;
}

void VideoWidget::bindTarget(const Target& target)
{
    glBindFramebuffer(GL_FRAMEBUFFER, target.fbo);
    glViewport(0, 0, target.width, target.height);
}

// Runs the passes over "source", alternating between the two scratch targets
// (which have the size of the source), and returns the last one written.
const VideoWidget::Target* VideoWidget::runShaders(const QList<ShaderPass>& passes, const Target* source, Target* scratch)
{
    const float clock = float(m_shaderClock.elapsed() / 1000.0);
    for (const ShaderPass& pass : passes) {
        if (!pass.program) {
            continue;
        }
        Target* destination = source == &scratch[0] ? &scratch[1] : &scratch[0];
        if (!ensureTarget(*destination, source->width, source->height)) {
            break;
        }
        bindTarget(*destination);
        pass.program->bind();
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, source->texture);
        pass.program->setUniformValue("s0", 0);
        pass.program->setUniformValue("p0", float(source->width), float(source->height),
                                      float(m_frameCounter & 0xffffff), clock);
        pass.program->setUniformValue("p1", 1.0f / source->width, 1.0f / source->height, 0.0f, 0.0f);
        pass.program->setUniformValue("texRotation", 1.0f, 0.0f, 0.0f, 1.0f);
        pass.program->setUniformValue("flipY", 0.0f);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        pass.program->release();
        source = destination;
    }
    return source;
}

// Draws a render target into the bound framebuffer / viewport.
void VideoWidget::drawScaled(const Target& source, int resizer, bool rotate, bool toScreen)
{
    m_scaleProgram->bind();
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, source.texture);
    m_scaleProgram->setUniformValue("tex0", 0);
    m_scaleProgram->setUniformValue("texSize0", float(source.width), float(source.height));
    m_scaleProgram->setUniformValue("resizer", resizer);
    if (toScreen && m_limitedOutput) {
        m_scaleProgram->setUniformValue("outputRange", 219.0f / 255.0f, 16.0f / 255.0f);
    } else {
        m_scaleProgram->setUniformValue("outputRange", 1.0f, 0.0f);
    }
    setRotation(m_scaleProgram, rotate ? rotation() : 0);
    m_scaleProgram->setUniformValue("flipY", toScreen ? 1.0f : 0.0f);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    m_scaleProgram->release();
}

// Video with pixel shaders: convert to RGB at the size of the video, run the
// pre-resize shaders, scale, run the post-resize shaders and show the result.
// Returns false when no shader is active (or the targets cannot be created).
bool VideoWidget::drawVideoShaded(const QRectF& rect)
{
    const auto active = [](const QList<ShaderPass>& passes, bool enabled) {
        return enabled && std::any_of(passes.begin(), passes.end(), [](const ShaderPass & pass) { return pass.program != nullptr; });
    };
    const bool pre = active(m_preShaders, m_preEnabled);
    const bool post = active(m_postShaders, m_postEnabled);
    // The edge adaptive scaler works on RGB and only makes sense when the
    // picture is enlarged; otherwise the bicubic filter takes its place.
    const bool rotated = rotation() == 90 || rotation() == 270;
    const double enlargement = rect.width() / std::max(rotated ? m_planes[0].height : m_planes[0].width, 1);
    const bool easu = m_resizer == 2 && enlargement > 1.05;
    const int scaler = easu ? 2 : std::min(m_resizer, 1);
    if (!pre && !post && !easu) {
        return false;
    }
    const int sourceW = std::min(m_planes[0].width, m_maxTextureSize);
    const int sourceH = std::min(m_planes[0].height, m_maxTextureSize);
    if (sourceW < 1 || sourceH < 1 || !ensureTarget(m_targets[0], sourceW, sourceH)) {
        return false;
    }

    glBindVertexArray(m_vao);

    bindTarget(m_targets[0]);
    setVideoUniforms();
    // At a 1:1 mapping the bicubic filter only affects the chroma planes.
    m_videoProgram->setUniformValue("resizer", std::min(m_resizer, 1));
    m_videoProgram->setUniformValue("outputRange", 1.0f, 0.0f);
    setRotation(m_videoProgram, 0);
    m_videoProgram->setUniformValue("flipY", 0.0f);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    m_videoProgram->release();

    const Target* result = &m_targets[0];
    if (pre) {
        result = runShaders(m_preShaders, result, &m_targets[0]);
    }

    if (post) {
        // Very large pictures (zoomed in) are processed at a reduced size.
        const double limit = std::min(1.0, m_maxTextureSize / std::max(rect.width(), rect.height()));
        const int outputW = std::max(int(rect.width() * limit), 1);
        const int outputH = std::max(int(rect.height() * limit), 1);
        if (ensureTarget(m_targets[2], outputW, outputH)) {
            bindTarget(m_targets[2]);
            drawScaled(*result, scaler, true, false);
            result = runShaders(m_postShaders, &m_targets[2], &m_targets[2]);
        }
    }

    const int windowH = int(height() * devicePixelRatioF());
    glBindFramebuffer(GL_FRAMEBUFFER, defaultFramebufferObject());
    glViewport(int(rect.x()), windowH - int(rect.y()) - int(rect.height()), int(rect.width()), int(rect.height()));
    const bool scaled = result == &m_targets[2] || result == &m_targets[3];
    drawScaled(*result, scaled ? 0 : scaler, !scaled, true);
    glBindVertexArray(0);
    return true;
}

// Uploads a premultiplied RGBA image into an overlay texture.
void VideoWidget::uploadOverlay(Overlay& overlay, const QImage& image)
{
    glActiveTexture(GL_TEXTURE0);
    if (!overlay.texture) {
        glGenTextures(1, &overlay.texture);
        glBindTexture(GL_TEXTURE_2D, overlay.texture);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    } else {
        glBindTexture(GL_TEXTURE_2D, overlay.texture);
    }
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, int(image.bytesPerLine() / 4));
    if (overlay.size != image.size()) {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, image.width(), image.height(), 0,
                     GL_RGBA, GL_UNSIGNED_BYTE, image.constBits());
        overlay.size = image.size();
    } else {
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, image.width(), image.height(),
                        GL_RGBA, GL_UNSIGNED_BYTE, image.constBits());
    }
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
}

// Blends an overlay texture over the given rectangle (device pixels).
void VideoWidget::drawOverlay(const Overlay& overlay, const QRectF& rect)
{
    if (!overlay.texture || rect.width() < 1.0 || rect.height() < 1.0) {
        return;
    }
    const int windowH = int(height() * devicePixelRatioF());
    glViewport(int(rect.x()), windowH - int(rect.y()) - int(rect.height()), int(rect.width()), int(rect.height()));
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    m_overlayProgram->bind();
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, overlay.texture);
    m_overlayProgram->setUniformValue("tex0", 0);
    m_overlayProgram->setUniformValue("texRotation", 1.0f, 0.0f, 0.0f, 1.0f);
    m_overlayProgram->setUniformValue("flipY", 1.0f);
    glBindVertexArray(m_vao);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glBindVertexArray(0);
    m_overlayProgram->release();
    glDisable(GL_BLEND);
}

void VideoWidget::drawSubtitles(const QRectF& rect)
{
    if (!m_core || !m_frame) {
        return;
    }
    // Subtitles are rendered at the size of the visible picture.
    const QSize frameSize(std::clamp(int(rect.width()), 16, 8192), std::clamp(int(rect.height()), 16, 8192));
    QImage image;
    const QSize videoSize(int(std::lround(m_frame->width / m_frameScale)), int(std::lround(m_frame->height / m_frameScale)));
    if (m_core->renderSubtitles(m_framePts, frameSize, videoSize, image)) {
        m_subVisible = !image.isNull();
        if (m_subVisible) {
            uploadOverlay(m_subOverlay, image);
        }
    }
    if (m_subVisible) {
        drawOverlay(m_subOverlay, rect);
    }
}

void VideoWidget::drawLogo()
{
    if (m_logo.isNull()) {
        return;
    }
    if (m_logoDirty) {
        uploadOverlay(m_logoOverlay, m_logo);
        m_logoDirty = false;
    }
    const double dpr = devicePixelRatioF();
    QSizeF size = m_logo.size();
    size *= std::min({ 1.0, width() * 0.8 / size.width(), height() * 0.8 / size.height() });
    const QRectF target((width() - size.width()) / 2.0 * dpr, (height() - size.height()) / 2.0 * dpr,
                        size.width() * dpr, size.height() * dpr);
    drawOverlay(m_logoOverlay, target);
}

// The OSD is painted into an image once per message and then drawn as a
// texture, which keeps QPainter out of the OpenGL state.
void VideoWidget::drawOsd()
{
    if (m_osdText.isEmpty()) {
        return;
    }
    const double dpr = devicePixelRatioF();
    if (m_osdDirty) {
        QFont font = this->font();
        font.setPixelSize(std::clamp(height() / 22, 14, 28));
        font.setBold(true);
        const QFontMetrics metrics(font);
        const int padding = metrics.height() / 3;
        const QRect textRect = metrics.boundingRect(QRect(0, 0, std::max(width() - 40, 100), height()),
                                                    Qt::AlignLeft | Qt::TextWordWrap, m_osdText);
        m_osdSize = QSizeF(textRect.width() + 2 * padding + 2, textRect.height() + 2 * padding);

        QImage image((m_osdSize * dpr).toSize(), QImage::Format_RGBA8888_Premultiplied);
        image.setDevicePixelRatio(dpr);
        image.fill(Qt::transparent);
        {
            QPainter painter(&image);
            painter.setRenderHint(QPainter::Antialiasing);
            painter.setFont(font);
            painter.setPen(Qt::NoPen);
            painter.setBrush(QColor(20, 30, 60, 200));
            painter.drawRoundedRect(QRectF(QPointF(0, 0), m_osdSize), 4, 4);
            painter.setPen(QColor(224, 224, 224));
            painter.drawText(QRectF(padding, padding, m_osdSize.width() - 2 * padding, m_osdSize.height() - 2 * padding),
                             Qt::AlignLeft | Qt::TextWordWrap, m_osdText);
        }
        uploadOverlay(m_osdOverlay, image);
        m_osdDirty = false;
    }
    drawOverlay(m_osdOverlay, QRectF(12 * dpr, 10 * dpr, m_osdOverlay.size.width(), m_osdOverlay.size.height()));
}

void VideoWidget::paintGL()
{
    const double dpr = devicePixelRatioF();
    glViewport(0, 0, int(width() * dpr), int(height() * dpr));
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_BLEND);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    if (!m_glReady) {
        return;
    }

    if (m_frame) {
        if (m_frameDirty) {
            m_texturesValid = uploadFrame();
            m_frameDirty = false;
            m_frameCounter++;
        }
        if (m_shadersDirty) {
            compileShaders();
        }
        if (m_texturesValid) {
            const QRectF rect = videoRect();
            if (rect.width() >= 1.0 && rect.height() >= 1.0) {
                drawVideo(rect);
                drawSubtitles(rect);
            }
        }
    } else {
        drawLogo();
    }
    drawOsd();

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, 0);
}

void VideoWidget::mousePressEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton) {
        m_pressed = true;
    }
    QOpenGLWidget::mousePressEvent(event);
}

void VideoWidget::mouseReleaseEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton && m_pressed) {
        m_pressed = false;
        if (rect().contains(event->pos())) {
            emit clicked();
        }
    }
    QOpenGLWidget::mouseReleaseEvent(event);
}

void VideoWidget::mouseDoubleClickEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton) {
        // The first click of the pair already toggled play/pause: undo it,
        // exactly like the original player does.
        emit clicked();
        emit doubleClicked();
    }
}

void VideoWidget::mouseMoveEvent(QMouseEvent* event)
{
    emit mouseMoved(event->pos());
    QOpenGLWidget::mouseMoveEvent(event);
}

void VideoWidget::wheelEvent(QWheelEvent* event)
{
    // Accumulate so that high resolution touchpads do not flood us with steps.
    m_wheelDelta += event->angleDelta().y();
    while (m_wheelDelta >= 120) {
        m_wheelDelta -= 120;
        emit wheelScrolled(1);
    }
    while (m_wheelDelta <= -120) {
        m_wheelDelta += 120;
        emit wheelScrolled(-1);
    }
    event->accept();
}
