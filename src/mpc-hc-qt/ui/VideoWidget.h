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

#include "../core/PlayerCore.h"

#include <QElapsedTimer>
#include <QImage>
#include <QList>
#include <QOpenGLExtraFunctions>
#include <QOpenGLShaderProgram>
#include <QOpenGLWidget>
#include <QTimer>

// Video output: uploads decoded YUV frames into textures, converts them to
// RGB in a fragment shader and draws subtitles and the OSD on top.
class VideoWidget : public QOpenGLWidget, public VideoSink, protected QOpenGLExtraFunctions
{
    Q_OBJECT

public:
    enum FrameMode { Half, Normal, Double, Stretch, FromInside, Zoom1, Zoom2, FromOutside };
    Q_ENUM(FrameMode)

    explicit VideoWidget(QWidget* parent = nullptr);
    ~VideoWidget() override;

    void setCore(PlayerCore* core) { m_core = core; }
    void setLogo(const QImage& logo);

    // VideoSink
    void presentFrame(AVFrame* frame, double pts, double sar, int rotation) override;
    void clearFrame() override;

    void setFrameMode(FrameMode mode);
    FrameMode frameMode() const { return m_frameMode; }
    // 0: as stored in the file (DAR), < 0: square pixels, > 0: forced ratio.
    void setAspectOverride(double ratio);
    double aspectOverride() const { return m_aspectOverride; }

    // Pan & scan
    void adjustZoom(double dx, double dy);
    void adjustPosition(double dx, double dy);
    void resetPanScan();
    // Rotates the picture in 90 degree steps (on top of the file's rotation).
    void rotateBy(int degrees);

    // Picture controls: brightness, contrast, saturation in -100..100,
    // hue in -180..180 degrees.
    void setColorControls(int brightness, int contrast, int hue, int saturation);
    // 0: bilinear, 1: bicubic, 2: edge adaptive upscaling (FSR 1.0 EASU)
    void setResizer(int resizer);
    // Output levels 16-235 instead of 0-255.
    void setLimitedOutput(bool limited);

    // Pixel shaders (GLSL). Pre-resize shaders run at the resolution of the
    // video, post-resize shaders at the resolution of the picture on screen.
    // A shader defines "vec4 process(vec2 tex)" and can use the sampler s0
    // and the parameters p0 (width, height, frame counter, clock in seconds)
    // and p1 (1 / width, 1 / height).
    struct ShaderSource {
        QString name;
        QString code;
    };
    void setShaders(const QList<ShaderSource>& preResize, const QList<ShaderSource>& postResize);
    void setShadersEnabled(bool preResize, bool postResize);
    // Fragment shaders of the renderer itself (conversion, scaling, overlays).
    static QList<QByteArray> builtinFragmentShaders(bool gles);
    // Complete fragment shader for the code of a user shader.
    static QByteArray shaderSource(const QString& code, bool gles);
    // Compiler output of the shaders that failed to build (empty if none).
    QString shaderLog() const { return m_shaderLog; }

    void showOsd(const QString& text, int durationMs = 3000);
    void setOsdEnabled(bool enabled) { m_osdEnabled = enabled; }

    bool hasFrame() const { return m_frame != nullptr; }
    // Size of the picture after aspect ratio correction and rotation.
    QSize displaySize() const;
    // Current frame converted to RGB at its display size, with the active
    // pixel shaders applied.
    QImage currentImage();
    // Runs the active shaders over an image: pre-resize shaders at its own
    // size, then scaling to targetSize and the post-resize shaders.
    QImage processImage(const QImage& image, QSize targetSize);

signals:
    void clicked();
    void doubleClicked();
    void wheelScrolled(int steps);
    void mouseMoved(const QPoint& position);
    void shadersCompiled(const QString& log);

protected:
    void initializeGL() override;
    void paintGL() override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;

private:
    struct Plane {
        GLuint texture = 0;
        int width = 0;
        int height = 0;
        GLenum internalFormat = 0;
    };

    void releaseGl();
    bool uploadFrame();
    void uploadPlane(int index, const uchar* data, int linesize, int width, int height,
                     GLenum internalFormat, GLenum format, GLenum type, int bytesPerPixel);
    struct Overlay {
        GLuint texture = 0;
        QSize size;
    };

    // Off-screen render target of the shader chain
    struct Target {
        GLuint fbo = 0;
        GLuint texture = 0;
        int width = 0;
        int height = 0;
    };
    struct ShaderPass {
        QString name;
        QString code;
        QOpenGLShaderProgram* program = nullptr;
    };

    void compileShaders();
    bool ensureTarget(Target& target, int width, int height);
    void bindTarget(const Target& target);
    void setVideoUniforms();
    const Target* runShaders(const QList<ShaderPass>& passes, const Target* source, Target* scratch);
    void drawScaled(const Target& source, int resizer, bool rotate, bool toScreen);
    bool drawVideoShaded(const QRectF& rect);
    void uploadOverlay(Overlay& overlay, const QImage& image);
    void drawOverlay(const Overlay& overlay, const QRectF& rect);
    void drawVideo(const QRectF& rect);
    void drawSubtitles(const QRectF& rect);
    void drawLogo();
    void drawOsd();
    QRectF videoRect() const;
    double pictureAspect() const;
    int rotation() const { return (m_rotation + m_userRotation) % 360; }

    PlayerCore* m_core = nullptr;
    QImage m_logo;

    AVFrame* m_frame = nullptr;
    double m_framePts = 0.0;
    double m_sar = 1.0;
    double m_frameScale = 1.0; // enlargement already applied to the frame
    int m_rotation = 0;
    bool m_frameDirty = false;

    // Shader input description of the uploaded frame
    int m_layout = 0; // 0: planar YUV, 1: semi-planar YUV, 2: RGBA
    float m_yuvScale[3] = { 1, 1, 1 };
    float m_yuvOffset[3] = { 0, 0, 0 };
    float m_colorMatrix[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
    int m_transfer = 0; // 0: SDR, 1: PQ, 2: HLG, 3: SDR with BT.2020 primaries
    bool m_texturesValid = false;

    FrameMode m_frameMode = FromInside;
    double m_aspectOverride = 0.0;
    double m_zoomX = 1.0;
    double m_zoomY = 1.0;
    double m_posX = 0.0;
    double m_posY = 0.0;
    int m_userRotation = 0;
    int m_brightness = 0;
    int m_contrast = 0;
    int m_hue = 0;
    int m_saturation = 0;
    int m_resizer = 1;
    bool m_limitedOutput = false;

    bool m_glReady = false;
    bool m_isGles = false;
    QOpenGLShaderProgram* m_videoProgram = nullptr;
    QOpenGLShaderProgram* m_overlayProgram = nullptr;
    QOpenGLShaderProgram* m_scaleProgram = nullptr;
    QList<ShaderPass> m_preShaders;
    QList<ShaderPass> m_postShaders;
    bool m_preEnabled = true;
    bool m_postEnabled = true;
    bool m_shadersDirty = false;
    QString m_shaderLog;
    Target m_targets[4]; // two at the video size, two at the output size
    bool m_floatTargets = false;
    int m_maxTextureSize = 4096;
    quint64 m_frameCounter = 0;
    QElapsedTimer m_shaderClock;
    GLuint m_vao = 0;
    GLuint m_vbo = 0;
    Plane m_planes[3];
    Overlay m_subOverlay;
    bool m_subVisible = false;
    Overlay m_logoOverlay;
    bool m_logoDirty = true;
    Overlay m_osdOverlay;
    QSizeF m_osdSize; // logical size of the rendered OSD box
    bool m_osdDirty = false;

    QString m_osdText;
    QTimer m_osdTimer;
    bool m_osdEnabled = true;

    bool m_pressed = false;
    int m_wheelDelta = 0;
};
