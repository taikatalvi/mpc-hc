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

#include "MainWindow.h"

#include "PlaylistWidget.h"
#include "DeviceDialog.h"
#include "EdlWidget.h"
#include "SeekBar.h"
#include "SubtitleDownloadDialog.h"
#include "ShaderDialog.h"
#include "SubresyncWidget.h"
#include "WebServer.h"
#include "../core/MediaUtils.h"
#include "../platform/AppleFrameProcessor.h"
#include "../platform/PowerActions.h"
#include "VideoWidget.h"

#include <QActionGroup>
#include <QApplication>
#include <QBuffer>
#include <QCheckBox>
#include <QCloseEvent>
#include <QCollator>
#include <QContextMenuEvent>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDir>
#include <QDockWidget>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QImageReader>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScreen>
#include <QSignalBlocker>
#include <QSlider>
#include <QStandardPaths>
#include <QSvgRenderer>
#include <QToolButton>
#include <QUrl>
#include <QUrlQuery>
#include <QVBoxLayout>
#include <QWindow>

#include <algorithm>
#include <cmath>

extern "C" {
#include <ass/ass.h>
#include <libavutil/avutil.h>
}

namespace
{
    const QStringList& mediaExtensions()
    {
        static const QStringList extensions = {
            // video
            "3g2", "3gp", "asf", "avi", "divx", "dv", "evo", "f4v", "flv", "m1v", "m2t", "m2ts", "m2v", "m4v", "mkv",
            "mk3d", "mov", "mp4", "mpe", "mpeg", "mpg", "mts", "mxf", "ogm", "ogv", "rm", "rmvb", "ts", "vob", "webm",
            "wmv", "wtv", "y4m",
            // audio
            "aac", "ac3", "aif", "aiff", "alac", "amr", "ape", "au", "dts", "eac3", "flac", "m4a", "m4b", "mka",
            "mp2", "mp3", "mpc", "oga", "ogg", "opus", "ra", "tak", "tta", "wav", "wma", "wv"
        };
        return extensions;
    }

    const QStringList& subtitleExtensions()
    {
        static const QStringList extensions = { "srt", "ass", "ssa", "vtt", "sub", "smi", "sup", "idx" };
        return extensions;
    }

    bool isUrl(const QString& text)
    {
        const QUrl url(text);
        return url.isValid() && url.scheme().length() > 1 && !url.isLocalFile();
    }

    QString toLocalPath(const QString& url)
    {
        const QUrl parsed(url);
        return parsed.isLocalFile() ? parsed.toLocalFile() : url;
    }

    QString fileDialogFilter()
    {
        QStringList patterns;
        for (const QString& extension : mediaExtensions()) {
            patterns << QStringLiteral("*.") + extension;
        }
        return QObject::tr("Media files (%1);;Playlists (*.m3u *.m3u8 *.mpcpl);;All files (*)").arg(patterns.join(QLatin1Char(' ')));
    }

    // Cuts one 16x16 cell out of the original toolbar strip and tints it.
    QIcon toolbarIcon(int index, const QColor& color, bool slash = false)
    {
        QSvgRenderer renderer(QStringLiteral(":/res/toolbar.svg"));
        QIcon icon;
        for (const int scale : { 1, 2, 3 }) {
            QImage image(16 * scale, 16 * scale, QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);
            {
                QPainter painter(&image);
                painter.setRenderHint(QPainter::Antialiasing);
                renderer.render(&painter, QRectF(-index * 16.0 * scale, 0.0, 240.0 * scale, 16.0 * scale));
                painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
                painter.fillRect(image.rect(), color);
                if (slash) {
                    painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
                    painter.setPen(QPen(QColor(230, 40, 40), 1.6 * scale));
                    painter.drawLine(QPointF(2.0 * scale, 2.0 * scale), QPointF(14.0 * scale, 14.0 * scale));
                }
            }
            QPixmap pixmap = QPixmap::fromImage(image);
            pixmap.setDevicePixelRatio(scale);
            icon.addPixmap(pixmap);
        }
        return icon;
    }

    bool parseTime(const QString& text, double& seconds)
    {
        const QStringList parts = text.trimmed().split(QLatin1Char(':'));
        if (parts.isEmpty() || parts.size() > 3) {
            return false;
        }
        double value = 0.0;
        for (const QString& part : parts) {
            bool ok = false;
            const double number = part.toDouble(&ok);
            if (!ok || number < 0.0) {
                return false;
            }
            value = value * 60.0 + number;
        }
        seconds = value;
        return true;
    }
}

// Central widget: the video with the control panel below it. In fullscreen
// the panel floats over the bottom of the picture instead of shrinking it.
class PlayerPane : public QWidget
{
public:
    PlayerPane(VideoWidget* video, QWidget* panel, QWidget* parent)
        : QWidget(parent), m_video(video), m_panel(panel) {
        m_video->setParent(this);
        m_panel->setParent(this);
        m_panel->setAutoFillBackground(true);
    }

    void setOverlay(bool overlay) {
        m_overlay = overlay;
        m_overlayShown = false;
        relayout();
    }

    void setPanelEnabled(bool enabled) {
        m_panelEnabled = enabled;
        relayout();
    }

    void setPanelShown(bool shown) {
        if (m_overlayShown != shown) {
            m_overlayShown = shown;
            relayout();
        }
    }

    int panelHeight() const { return m_panelEnabled ? m_panel->sizeHint().height() : 0; }

    void relayout() {
        const int h = panelHeight();
        if (!m_overlay) {
            m_video->setGeometry(0, 0, width(), std::max(height() - h, 0));
            m_panel->setGeometry(0, height() - h, width(), h);
            m_panel->setVisible(h > 0);
        } else {
            m_video->setGeometry(rect());
            const bool show = m_overlayShown && h > 0;
            m_panel->setGeometry(0, height() - h, width(), h);
            m_panel->setVisible(show);
            if (show) {
                m_panel->raise();
            }
        }
    }

    QSize sizeHint() const override { return QSize(640, 360 + panelHeight()); }
    QSize minimumSizeHint() const override { return QSize(200, 60 + panelHeight()); }

protected:
    void resizeEvent(QResizeEvent*) override { relayout(); }

private:
    VideoWidget* m_video;
    QWidget* m_panel;
    bool m_overlay = false;
    bool m_overlayShown = false;
    bool m_panelEnabled = true;
};

MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent)
    , m_core(new PlayerCore(this))
{
    m_settings.load();
    setAcceptDrops(true);
    setWindowTitle(QStringLiteral("MPC-HC"));

    m_video = new VideoWidget;
    m_video->setCore(m_core);
    m_video->setLogo(QImage(QStringLiteral(":/res/logo.png")));
    m_video->setOsdEnabled(m_settings.showOsd);
    m_video->setFrameMode(VideoWidget::FrameMode(std::clamp(m_settings.frameMode, 0, 7)));
    m_core->setVideoSink(m_video);

    createControls();

    m_playlist = new PlaylistWidget(this);
    m_playlistDock = new QDockWidget(tr("Playlist"), this);
    m_playlistDock->setObjectName(QStringLiteral("PlaylistDock"));
    m_playlistDock->setWidget(m_playlist);
    addDockWidget(Qt::RightDockWidgetArea, m_playlistDock);
    m_playlistDock->setVisible(m_settings.showPlaylist);

    m_subresync = new SubresyncWidget(m_core, this);
    m_subresyncDock = new QDockWidget(tr("Subresync"), this);
    m_subresyncDock->setObjectName(QStringLiteral("SubresyncDock"));
    m_subresyncDock->setWidget(m_subresync);
    addDockWidget(Qt::BottomDockWidgetArea, m_subresyncDock);
    m_subresyncDock->setVisible(m_settings.showSubresync);

    m_edl = new EdlWidget(this);
    m_edlDock = new QDockWidget(tr("Edit List Editor"), this);
    m_edlDock->setObjectName(QStringLiteral("EdlDock"));
    m_edlDock->setWidget(m_edl);
    addDockWidget(Qt::BottomDockWidgetArea, m_edlDock);
    m_edlDock->setVisible(m_settings.showEdl);
    connect(m_edl, &EdlWidget::seekRequested, this, [this](double position) { m_core->seek(position); });
    connect(m_edl, &EdlWidget::message, this, [this](const QString& text) { osd(text); });
    connect(m_subresync, &SubresyncWidget::seekRequested, this, [this](double position) { m_core->seek(position); });
    connect(m_subresync, &SubresyncWidget::timingChanged, this, [this] { m_video->update(); });

    createActions();
    createMenus();
    updateIcons();
    applyPanelVisibility();

    connect(m_core, &PlayerCore::mediaOpened, this, &MainWindow::onMediaOpened);
    connect(m_core, &PlayerCore::openFailed, this, &MainWindow::onOpenFailed);
    connect(m_core, &PlayerCore::endOfFile, this, &MainWindow::onEndOfFile, Qt::QueuedConnection);
    connect(m_core, &PlayerCore::stateChanged, this, &MainWindow::onStateChanged);
    connect(m_core, &PlayerCore::filterError, this, [this](const QString& message) { osd(message); });
    connect(m_video, &VideoWidget::shadersCompiled, this, [this](const QString& log) {
        if (log.isEmpty()) {
            return;
        }
        // Tell which of the two lists has a shader that does not compile.
        const auto failed = [&log](const QStringList& names) {
            return std::any_of(names.begin(), names.end(), [&log](const QString& name) {
                return log.startsWith(name + QStringLiteral(":\n"))
                       || log.contains(QStringLiteral("\n\n") + name + QStringLiteral(":\n"));
            });
        };
        const bool pre = failed(m_settings.shadersPre);
        const bool post = failed(m_settings.shadersPost);
        osd(pre && post ? tr("Failed to set both pre-resize and post-resize shaders")
            : post ? tr("Failed to set post-resize shaders") : tr("Failed to set pre-resize shaders"));
    });

    connect(m_video, &VideoWidget::clicked, this, [this] {
        if (m_core->isOpen()) {
            m_core->togglePlayPause();
        }
    });
    connect(m_video, &VideoWidget::doubleClicked, this, &MainWindow::toggleFullscreen);
    connect(m_video, &VideoWidget::wheelScrolled, this, [this](int steps) {
        setVolume(m_settings.volume + steps * m_settings.volumeStep);
    });

    connect(m_seekBar, &SeekBar::seekRequested, this, [this](double seconds, bool finished) {
        // Fast key frame seeks while dragging, an exact one on release.
        m_core->seek(seconds, finished);
    });
    connect(m_playlist, &PlaylistWidget::activated, this, [this](int index) { playIndex(index); });
    connect(m_playlist, &PlaylistWidget::addRequested, this, [this] {
        const QStringList files = QFileDialog::getOpenFileNames(this, tr("Add Files"), QString(), fileDialogFilter());
        if (!files.isEmpty()) {
            m_playlist->addItems(expandPaths(files));
        }
    });
    connect(m_playlistDock, &QDockWidget::visibilityChanged, this, [this](bool visible) {
        if (!isFullScreen() && !isMinimized()) {
            m_settings.showPlaylist = visible;
            command(QStringLiteral("view.playlist"))->setChecked(visible);
        }
    });

    connect(m_edlDock, &QDockWidget::visibilityChanged, this, [this](bool visible) {
        if (!isFullScreen() && !isMinimized()) {
            m_settings.showEdl = visible;
            command(QStringLiteral("view.edl"))->setChecked(visible);
        }
    });
    connect(m_subresyncDock, &QDockWidget::visibilityChanged, this, [this](bool visible) {
        if (!isFullScreen() && !isMinimized()) {
            m_settings.showSubresync = visible;
            command(QStringLiteral("view.subresync"))->setChecked(visible);
        }
    });

    m_uiTimer.setInterval(100);
    connect(&m_uiTimer, &QTimer::timeout, this, &MainWindow::updateUi);
    m_uiTimer.start();

    m_fullscreenTimer.setInterval(200);
    connect(&m_fullscreenTimer, &QTimer::timeout, this, &MainWindow::fullscreenTick);

    m_messageTimer.setSingleShot(true);
    connect(&m_messageTimer, &QTimer::timeout, this, [this] {
        m_message.clear();
        updateUi();
    });

    setVolume(m_settings.volume, false);
    setMuted(m_settings.muted);
    m_core->subtitles()->setFontScale(m_settings.subtitleScale / 100.0);
    m_core->subtitles()->setPosition(m_settings.subtitlePosition);
    applyEngineSettings();
    applyShaders();

    QSettings settings;
    if (!restoreGeometry(settings.value("window/geometry").toByteArray())) {
        resize(720, 480);
    }
    restoreState(settings.value("window/state").toByteArray());
    if (isFullScreen()) {
        showNormal();
    }
    if (m_settings.alwaysOnTop) {
        setWindowFlag(Qt::WindowStaysOnTopHint, true);
    }
    onStateChanged(m_core->state());
}

MainWindow::~MainWindow()
{
    m_core->setVideoSink(nullptr);
    m_core->close();
}

void MainWindow::setStartOptions(const StartOptions& options)
{
    m_startOptions = options;
    if (options.volume >= 0) {
        setVolume(options.volume, false);
    }
    if (options.mute) {
        setMuted(true);
    }
    m_pendingFullscreen = options.fullscreen;
}

// ---------------------------------------------------------------------------
// Construction
// ---------------------------------------------------------------------------

void MainWindow::createControls()
{
    auto* panel = new QWidget;
    auto* panelLayout = new QVBoxLayout(panel);
    panelLayout->setContentsMargins(0, 0, 0, 0);
    panelLayout->setSpacing(0);

    m_seekBar = new SeekBar(panel);
    panelLayout->addWidget(m_seekBar);

    m_controls = new QWidget(panel);
    auto* controlsLayout = new QHBoxLayout(m_controls);
    controlsLayout->setContentsMargins(6, 1, 8, 1);
    controlsLayout->setSpacing(1);

    auto addButton = [&](int icon, const QString& commandId, const QString& toolTip, bool checkable = false) {
        auto* button = new QToolButton(m_controls);
        button->setAutoRaise(true);
        button->setFocusPolicy(Qt::NoFocus);
        button->setIconSize(QSize(16, 16));
        button->setToolTip(toolTip);
        button->setCheckable(checkable);
        const auto run = [this, commandId] {
            if (QAction* action = command(commandId)) {
                action->trigger();
            }
            onStateChanged(m_core->state());
        };
        if (checkable) {
            // "toggled" also fires when the button is operated through the
            // accessibility interface, which does not emit "clicked".
            connect(button, &QToolButton::toggled, this, run);
        } else {
            connect(button, &QToolButton::clicked, this, run);
        }
        controlsLayout->addWidget(button);
        m_iconButtons.append({ button, icon });
        return button;
    };

    m_playButton = addButton(0, QStringLiteral("play.play"), tr("Play"), true);
    m_pauseButton = addButton(1, QStringLiteral("play.pause"), tr("Pause"), true);
    m_stopButton = addButton(2, QStringLiteral("play.stop"), tr("Stop"), true);
    controlsLayout->addSpacing(10);
    addButton(4, QStringLiteral("navigate.previous"), tr("Previous"));
    addButton(5, QStringLiteral("play.decRate"), tr("Decrease Rate"));
    addButton(6, QStringLiteral("play.incRate"), tr("Increase Rate"));
    addButton(7, QStringLiteral("navigate.next"), tr("Next"));
    controlsLayout->addSpacing(10);
    addButton(9, QStringLiteral("play.frameStep"), tr("Frame Step"));
    controlsLayout->addStretch(1);
    m_muteButton = addButton(12, QStringLiteral("volume.mute"), tr("Mute"));

    m_volumeSlider = new QSlider(Qt::Horizontal, m_controls);
    m_volumeSlider->setRange(0, 100);
    m_volumeSlider->setFixedWidth(80);
    m_volumeSlider->setFocusPolicy(Qt::NoFocus);
    m_volumeSlider->setToolTip(tr("Volume"));
    connect(m_volumeSlider, &QSlider::valueChanged, this, [this](int value) {
        if (value != m_settings.volume) {
            setVolume(value, false);
        }
    });
    controlsLayout->addWidget(m_volumeSlider);
    panelLayout->addWidget(m_controls);

    m_infoLabel = new QLabel(panel);
    m_infoLabel->setContentsMargins(8, 2, 8, 2);
    m_infoLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    panelLayout->addWidget(m_infoLabel);

    m_statsLabel = new QLabel(panel);
    m_statsLabel->setContentsMargins(8, 2, 8, 2);
    m_statsLabel->setTextInteractionFlags(Qt::NoTextInteraction);
    m_statsLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    panelLayout->addWidget(m_statsLabel);

    m_statusRow = new QWidget(panel);
    auto* statusLayout = new QHBoxLayout(m_statusRow);
    statusLayout->setContentsMargins(8, 2, 8, 3);
    m_stateLabel = new QLabel(m_statusRow);
    m_timeLabel = new QLabel(m_statusRow);
    m_stateLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    statusLayout->addWidget(m_stateLabel, 1);
    statusLayout->addWidget(m_timeLabel, 0, Qt::AlignRight);
    panelLayout->addWidget(m_statusRow);

    m_pane = new PlayerPane(m_video, panel, this);
    setCentralWidget(m_pane);
}

void MainWindow::updateIcons()
{
    const QColor color = palette().color(QPalette::ButtonText);
    for (const auto& entry : m_iconButtons) {
        if (entry.first == m_muteButton) {
            continue;
        }
        entry.first->setIcon(toolbarIcon(entry.second, color));
    }
    m_muteButton->setIcon(m_settings.muted ? toolbarIcon(13, color, true) : toolbarIcon(12, color));
}

QAction* MainWindow::addCommand(const QString& id, const QString& text, const QKeySequence& key,
                                const std::function<void()>& handler, bool checkable)
{
    auto* action = new QAction(text, this);
    action->setCheckable(checkable);
    action->setShortcutContext(Qt::WindowShortcut);
    const auto it = m_settings.shortcuts.constFind(id);
    action->setShortcut(it != m_settings.shortcuts.constEnd() ? QKeySequence(it.value().toString()) : key);
    // Role detection by title would move e.g. "Exit" items around on macOS
    // unpredictably; only the designated actions get a role (see createMenus).
    action->setMenuRole(QAction::NoRole);
    connect(action, &QAction::triggered, this, handler);
    addAction(action); // keeps the shortcut alive when the menu bar is hidden
    m_commands.append({ id, action, key });
    return action;
}

QAction* MainWindow::command(const QString& id) const
{
    for (const Command& cmd : m_commands) {
        if (cmd.id == id) {
            return cmd.action;
        }
    }
    return nullptr;
}

void MainWindow::createActions()
{
    using K = QKeySequence;
    const auto keypad = [](int key, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
        return K(QKeyCombination(modifiers | Qt::KeypadModifier, Qt::Key(key)));
    };

#ifdef Q_OS_MACOS
    const K quickOpenKey(Qt::CTRL | Qt::SHIFT | Qt::Key_O);
    const K exitKey(QKeySequence::Quit);
#else
    const K quickOpenKey(Qt::CTRL | Qt::Key_Q);
    const K exitKey(Qt::ALT | Qt::Key_X);
#endif

    // File
    addCommand("file.quickOpen", tr("&Quick Open File..."), quickOpenKey, [this] { quickOpen(); });
    addCommand("file.open", tr("&Open File/URL..."), K(Qt::CTRL | Qt::Key_O), [this] { openFileOrUrl(); });
    addCommand("file.openDirectory", tr("Open Dir&ectory..."), K(), [this] { openDirectory(); });
    addCommand("file.openDisc", tr("Open &DVD/BD..."), K(Qt::CTRL | Qt::Key_D), [this] { openDisc(); });
    addCommand("file.saveCopy", tr("&Save a Copy..."), K(), [this] { saveCopy(); });
    addCommand("file.saveThumbnails", tr("Save &Thumbnails..."), K(), [this] { saveThumbnails(); });
    addCommand("file.saveSubtitles", tr("Save S&ubtitles..."), K(Qt::CTRL | Qt::Key_S), [this] { saveSubtitles(); });
    addCommand("file.close", tr("&Close"), K(Qt::CTRL | Qt::Key_C), [this] { closeMedia(); });
    addCommand("file.saveImage", tr("Save &Image..."), K(Qt::ALT | Qt::Key_I), [this] { saveImage(false); });
    addCommand("file.saveImageAuto", tr("Save Image (&auto)"), K(Qt::Key_F5), [this] { saveImage(true); });
    addCommand("file.loadSubtitles", tr("&Load Subtitles..."), K(Qt::CTRL | Qt::Key_L), [this] { loadSubtitles(); });
    addCommand("file.properties", tr("P&roperties"), K(Qt::SHIFT | Qt::Key_F10), [this] { showProperties(); });
    addCommand("file.exit", tr("E&xit"), exitKey, [this] { close(); });

    // View
    addCommand("view.seekBar", tr("See&k Bar"), K(Qt::CTRL | Qt::Key_1), [this] {
        m_settings.showSeekBar = !m_settings.showSeekBar;
        applyPanelVisibility();
    }, true);
    addCommand("view.controls", tr("&Controls"), K(Qt::CTRL | Qt::Key_2), [this] {
        m_settings.showControls = !m_settings.showControls;
        applyPanelVisibility();
    }, true);
    addCommand("view.information", tr("&Information"), K(Qt::CTRL | Qt::Key_3), [this] {
        m_settings.showInformation = !m_settings.showInformation;
        applyPanelVisibility();
    }, true);
    addCommand("view.edl", tr("Edit List Editor"), K(), [this] {
        m_edlDock->setVisible(!m_edlDock->isVisible());
    }, true)->setChecked(m_settings.showEdl);
    addCommand("edl.in", tr("EDL set In"), K(), [this] { m_edl->setIn(); });
    addCommand("edl.out", tr("EDL set Out"), K(), [this] { m_edl->setOut(); });
    addCommand("edl.newClip", tr("EDL new clip"), K(), [this] { m_edl->newClip(); });
    addCommand("edl.save", tr("EDL save"), K(), [this] { m_edl->save(); });
    addCommand("file.openDevice", tr("Open De&vice..."), K(Qt::CTRL | Qt::Key_V), [this] { openDevice(); });
    addCommand("file.downloadSubtitles", tr("&Download Subtitles..."), K(Qt::Key_D), [this] { downloadSubtitles(); });
    addCommand("audio.customMapping", tr("Toggle custom channel mapping"), K(), [this] {
        m_settings.channelMapping = !m_settings.channelMapping;
        applyEngineSettings();
        osd(m_settings.channelMapping ? tr("Custom channel mapping: On") : tr("Custom channel mapping: Off"));
    }, true)->setChecked(m_settings.channelMapping);
    addCommand("view.subresync", tr("Su&bresync"), K(Qt::CTRL | Qt::Key_6), [this] {
        m_subresyncDock->setVisible(!m_subresyncDock->isVisible());
    }, true);
    addCommand("view.statistics", tr("&Statistics"), K(Qt::CTRL | Qt::Key_4), [this] {
        m_settings.showStatistics = !m_settings.showStatistics;
        applyPanelVisibility();
    }, true);
    addCommand("view.status", tr("St&atus"), K(Qt::CTRL | Qt::Key_5), [this] {
        m_settings.showStatus = !m_settings.showStatus;
        applyPanelVisibility();
    }, true);
    addCommand("view.playlist", tr("Pla&ylist"), K(Qt::CTRL | Qt::Key_7), [this] {
        m_playlistDock->setVisible(!m_playlistDock->isVisible());
    }, true);
    addCommand("view.presetMinimal", tr("&Minimal"), K(Qt::Key_1), [this] { setViewPreset(0); });
    addCommand("view.presetCompact", tr("&Compact"), K(Qt::Key_2), [this] { setViewPreset(1); });
    addCommand("view.presetNormal", tr("&Normal"), K(Qt::Key_3), [this] { setViewPreset(2); });
    addCommand("view.fullscreen", tr("F&ull Screen"), K(Qt::ALT | Qt::Key_Return), [this] { toggleFullscreen(); });
    addCommand("view.fullscreen2", tr("Full Screen (secondary)"), K(Qt::Key_F11), [this] { toggleFullscreen(); });
    addCommand("view.zoom50", tr("&50%"), K(Qt::ALT | Qt::Key_1), [this] { zoom(0.5); });
    addCommand("view.zoom100", tr("&100%"), K(Qt::ALT | Qt::Key_2), [this] { zoom(1.0); });
    addCommand("view.zoom200", tr("&200%"), K(Qt::ALT | Qt::Key_3), [this] { zoom(2.0); });
    addCommand("view.zoomAutoFit", tr("Auto &Fit"), K(Qt::ALT | Qt::Key_4), [this] { zoomAutoFit(); });

    static const struct {
        const char* id;
        const char* text;
        VideoWidget::FrameMode mode;
    } frameModes[] = {
        { "view.vfHalf", QT_TR_NOOP("&Half Size"), VideoWidget::Half },
        { "view.vfNormal", QT_TR_NOOP("&Normal Size"), VideoWidget::Normal },
        { "view.vfDouble", QT_TR_NOOP("&Double Size"), VideoWidget::Double },
        { "view.vfStretch", QT_TR_NOOP("&Stretch To Window"), VideoWidget::Stretch },
        { "view.vfInside", QT_TR_NOOP("Touch Window From &Inside"), VideoWidget::FromInside },
        { "view.vfZoom1", QT_TR_NOOP("Zoom &1"), VideoWidget::Zoom1 },
        { "view.vfZoom2", QT_TR_NOOP("Zoom &2"), VideoWidget::Zoom2 },
        { "view.vfOutside", QT_TR_NOOP("Touch Window From &Outside"), VideoWidget::FromOutside },
    };
    m_frameModeGroup = new QActionGroup(this);
    for (const auto& entry : frameModes) {
        const VideoWidget::FrameMode mode = entry.mode;
        QAction* action = addCommand(entry.id, tr(entry.text), K(), [this, mode] {
            m_settings.frameMode = mode;
            m_video->setFrameMode(mode);
        }, true);
        action->setChecked(m_video->frameMode() == mode);
        m_frameModeGroup->addAction(action);
    }

    static const struct {
        const char* id;
        const char* text;
        double ratio;
    } aspects[] = {
        { "view.arDefault", QT_TR_NOOP("&Default (DAR)"), 0.0 },
        { "view.ar43", QT_TR_NOOP("&4:3"), 4.0 / 3.0 },
        { "view.ar54", QT_TR_NOOP("&5:4"), 5.0 / 4.0 },
        { "view.ar169", QT_TR_NOOP("&16:9"), 16.0 / 9.0 },
        { "view.ar235", QT_TR_NOOP("&235:100"), 2.35 },
        { "view.ar185", QT_TR_NOOP("1&85:100"), 1.85 },
        { "view.arSar", QT_TR_NOOP("Assume &square pixels (SAR)"), -1.0 },
    };
    m_aspectGroup = new QActionGroup(this);
    for (const auto& entry : aspects) {
        const double ratio = entry.ratio;
        QAction* action = addCommand(entry.id, tr(entry.text), K(), [this, ratio] { m_video->setAspectOverride(ratio); }, true);
        action->setChecked(ratio == 0.0);
        m_aspectGroup->addAction(action);
    }

    addCommand("view.pnsIncSize", tr("&Increase Size"), keypad(Qt::Key_9), [this] { m_video->adjustZoom(1.02, 1.02); });
    addCommand("view.pnsDecSize", tr("&Decrease Size"), keypad(Qt::Key_1), [this] { m_video->adjustZoom(1 / 1.02, 1 / 1.02); });
    addCommand("view.pnsIncWidth", tr("I&ncrease Width"), keypad(Qt::Key_6), [this] { m_video->adjustZoom(1.02, 1.0); });
    addCommand("view.pnsDecWidth", tr("D&ecrease Width"), keypad(Qt::Key_4), [this] { m_video->adjustZoom(1 / 1.02, 1.0); });
    addCommand("view.pnsIncHeight", tr("In&crease Height"), keypad(Qt::Key_8), [this] { m_video->adjustZoom(1.0, 1.02); });
    addCommand("view.pnsDecHeight", tr("Decre&ase Height"), keypad(Qt::Key_2), [this] { m_video->adjustZoom(1.0, 1 / 1.02); });
    addCommand("view.pnsRight", tr("Move &Right"), keypad(Qt::Key_6, Qt::ControlModifier), [this] { m_video->adjustPosition(0.01, 0.0); });
    addCommand("view.pnsLeft", tr("Move &Left"), keypad(Qt::Key_4, Qt::ControlModifier), [this] { m_video->adjustPosition(-0.01, 0.0); });
    addCommand("view.pnsUp", tr("Move &Up"), keypad(Qt::Key_8, Qt::ControlModifier), [this] { m_video->adjustPosition(0.0, -0.01); });
    addCommand("view.pnsDown", tr("Move &Down"), keypad(Qt::Key_2, Qt::ControlModifier), [this] { m_video->adjustPosition(0.0, 0.01); });
    addCommand("view.pnsRotateCw", tr("Rotate Clockwise"), keypad(Qt::Key_3, Qt::AltModifier), [this] { m_video->rotateBy(90); });
    addCommand("view.pnsRotateCcw", tr("Rotate Counterclockwise"), keypad(Qt::Key_1, Qt::AltModifier), [this] { m_video->rotateBy(270); });
    addCommand("view.pnsReset", tr("Re&set"), keypad(Qt::Key_5), [this] { m_video->resetPanScan(); });

    // Renderer settings
    const auto makeGroup = [this](QActionGroup*& group, const QList<QPair<const char*, QString>>& entries,
                                  int current, const std::function<void(int)>& apply) {
        group = new QActionGroup(this);
        for (int i = 0; i < entries.size(); i++) {
            QAction* action = addCommand(QString::fromLatin1(entries[i].first), entries[i].second, QKeySequence(),
                                         [apply, i] { apply(i); }, true);
            action->setChecked(i == current);
            group->addAction(action);
        }
    };
    makeGroup(m_deinterlaceGroup, { { "video.deintOff", tr("Off") }, { "video.deintAuto", tr("Auto") },
                                    { "video.deintOn", tr("Always") } },
              m_settings.deinterlace, [this](int value) {
        m_settings.deinterlace = value;
        applyEngineSettings();
    });
    makeGroup(m_resizerGroup, { { "video.resizerBilinear", tr("Bilinear") }, { "video.resizerBicubic", tr("Bicubic") },
                                { "video.resizerFsr", QStringLiteral("FSR 1.0 (EASU)") } },
              m_settings.resizer, [this](int value) {
        m_settings.resizer = value;
        applyEngineSettings();
    });
    makeGroup(m_rangeGroup, { { "video.range0", tr("&0 - 255") }, { "video.range16", tr("&16 - 235") } },
              m_settings.limitedOutput ? 1 : 0, [this](int value) {
        m_settings.limitedOutput = value == 1;
        applyEngineSettings();
    });

    // Enhancement
    addCommand("enhance.toggle", tr("Enhancement"), K(Qt::CTRL | Qt::SHIFT | Qt::Key_E), [this] {
        m_settings.enhance = !m_settings.enhance;
        command(QStringLiteral("enhance.toggle"))->setChecked(m_settings.enhance);
        applyEnhancement();
        osd(m_settings.enhance ? tr("Enhancement: On") : tr("Enhancement: Off"));
    }, true)->setChecked(m_settings.enhance);
    addCommand("enhance.upscale", tr("Upscaling (FSR)"), K(), [this] {
        m_settings.enhanceUpscale = !m_settings.enhanceUpscale;
        applyEnhancement();
    }, true)->setChecked(m_settings.enhanceUpscale);
    addCommand("enhance.neural", tr("Neural Processing (macOS)"), K(), [this] {
        m_settings.enhanceNeural = !m_settings.enhanceNeural;
        applyEnhancement();
    }, true)->setChecked(m_settings.enhanceNeural);
    makeGroup(m_sharpenGroup, { { "enhance.sharpen0", tr("Off") }, { "enhance.sharpen1", tr("Low") },
                                { "enhance.sharpen2", tr("Medium") }, { "enhance.sharpen3", tr("High") } },
              std::clamp(m_settings.enhanceSharpen, 0, 3), [this](int value) {
        m_settings.enhanceSharpen = value;
        applyEnhancement();
    });
    makeGroup(m_denoiseGroup, { { "enhance.denoise0", tr("Off") }, { "enhance.denoise1", tr("Low") },
                                { "enhance.denoise2", tr("Medium") }, { "enhance.denoise3", tr("High") } },
              std::clamp(m_settings.enhanceDenoise, 0, 3), [this](int value) {
        m_settings.enhanceDenoise = value;
        applyEnhancement();
    });
    makeGroup(m_motionGroup, { { "enhance.motion0", tr("Off") }, { "enhance.motion1", tr("Frame Blending") },
                               { "enhance.motion2", tr("Motion Compensation") } },
              std::clamp(m_settings.enhanceMotion, 0, 2), [this](int value) {
        m_settings.enhanceMotion = value;
        applyEnhancement();
    });

    addCommand("shaders.select", tr("&Select Shaders..."), K(), [this] { selectShaders(); });
    addCommand("shaders.togglePre", tr("Toggle Pre-Resize Shaders"), K(Qt::CTRL | Qt::Key_P),
               [this] { toggleShaders(false); }, true)->setChecked(m_settings.shadersPreEnabled);
    addCommand("shaders.togglePost", tr("Toggle Post-Resize Shaders"), K(Qt::CTRL | Qt::ALT | Qt::Key_P),
               [this] { toggleShaders(true); }, true)->setChecked(m_settings.shadersPostEnabled);
    addCommand("shaders.presetNext", tr("Next Shader Preset"), K(), [this] { stepShaderPreset(1); });
    addCommand("shaders.presetPrev", tr("Prev Shader Preset"), K(), [this] { stepShaderPreset(-1); });

    addCommand("color.brightnessInc", tr("Brightness increase"), K(), [this] { changeColor(0, 1); });
    addCommand("color.brightnessDec", tr("Brightness decrease"), K(), [this] { changeColor(0, -1); });
    addCommand("color.contrastInc", tr("Contrast increase"), K(), [this] { changeColor(1, 1); });
    addCommand("color.contrastDec", tr("Contrast decrease"), K(), [this] { changeColor(1, -1); });
    addCommand("color.hueInc", tr("Hue increase"), K(), [this] { changeColor(2, 1); });
    addCommand("color.hueDec", tr("Hue decrease"), K(), [this] { changeColor(2, -1); });
    addCommand("color.saturationInc", tr("Saturation increase"), K(), [this] { changeColor(3, 1); });
    addCommand("color.saturationDec", tr("Saturation decrease"), K(), [this] { changeColor(3, -1); });
    addCommand("color.reset", tr("Reset color settings"), K(), [this] { changeColor(-1, 0); });

    addCommand("audio.normalize", tr("Normalize"), K(), [this] {
        m_settings.normalize = !m_settings.normalize;
        applyEngineSettings();
        osd(m_settings.normalize ? tr("Normalize: On") : tr("Normalize: Off"));
    }, true)->setChecked(m_settings.normalize);
    addCommand("audio.boostInc", tr("Volume boost increase"), K(), [this] { changeBoost(10); });
    addCommand("audio.boostDec", tr("Volume boost decrease"), K(), [this] { changeBoost(-10); });

    addCommand("view.onTop", tr("&Always on Top"), K(Qt::CTRL | Qt::Key_A), [this] { setAlwaysOnTop(!m_settings.alwaysOnTop); }, true)
    ->setChecked(m_settings.alwaysOnTop);
    addCommand("view.osdTime", tr("Display Current T&ime"), K(Qt::CTRL | Qt::Key_I), [this] {
        if (m_core->isOpen()) {
            m_video->showOsd(SeekBar::formatTime(m_core->position()) + QStringLiteral(" / ") + SeekBar::formatTime(m_core->duration()));
        }
    });
    addCommand("view.osdFileName", tr("Show &File Name"), K(Qt::Key_N), [this] {
        if (m_core->isOpen()) {
            m_video->showOsd(PlaylistWidget::displayName(m_currentUrl));
        }
    });
    addCommand("view.options", tr("&Options..."), K(Qt::Key_O), [this] { showOptions(); });

    // Play
    addCommand("play.playPause", tr("&Play/Pause"), K(Qt::Key_Space), [this] { m_core->togglePlayPause(); });
    addCommand("play.play", tr("Play"), K(), [this] { m_core->play(); });
    addCommand("play.pause", tr("Pause"), K(), [this] { m_core->pause(); });
    addCommand("play.stop", tr("&Stop"), K(Qt::Key_Period), [this] { m_core->stop(); });
    addCommand("play.frameStep", tr("Fra&me Step"), K(Qt::CTRL | Qt::Key_Right), [this] { m_core->stepFrame(); });
    addCommand("play.frameStepBack", tr("Frame Step Back"), K(Qt::CTRL | Qt::Key_Left), [this] { m_core->stepFrameBack(); });
    addCommand("play.decRate", tr("&Decrease Rate"), K(Qt::CTRL | Qt::Key_Down), [this] { changeSpeed(-1); });
    addCommand("play.incRate", tr("&Increase Rate"), K(Qt::CTRL | Qt::Key_Up), [this] { changeSpeed(1); });
    addCommand("play.resetRate", tr("R&eset Rate"), K(Qt::CTRL | Qt::Key_R), [this] { changeSpeed(0); });
    addCommand("play.audioDelayInc", tr("Audio Delay +10 ms"), K(Qt::Key_Plus), [this] { changeAudioDelay(10); });
    addCommand("play.audioDelayDec", tr("Audio Delay -10 ms"), K(Qt::Key_Minus), [this] { changeAudioDelay(-10); });
    addCommand("play.seekForwardSmall", tr("Jump Forward (small)"), K(), [this] { seekBy(m_settings.seekSmallMs, true); });
    addCommand("play.seekBackwardSmall", tr("Jump Backward (small)"), K(), [this] { seekBy(-m_settings.seekSmallMs, true); });
    addCommand("play.seekForwardMedium", tr("Jump Forward (medium)"), K(Qt::Key_Right), [this] { seekBy(m_settings.seekMediumMs, true); });
    addCommand("play.seekBackwardMedium", tr("Jump Backward (medium)"), K(Qt::Key_Left), [this] { seekBy(-m_settings.seekMediumMs, true); });
    addCommand("play.seekForwardLarge", tr("Jump Forward (large)"), K(), [this] { seekBy(m_settings.seekLargeMs, true); });
    addCommand("play.seekBackwardLarge", tr("Jump Backward (large)"), K(), [this] { seekBy(-m_settings.seekLargeMs, true); });
    addCommand("play.seekForwardKey", tr("Jump Forward (keyframe)"), K(Qt::SHIFT | Qt::Key_Right), [this] { seekBy(m_settings.seekMediumMs, false); });
    addCommand("play.seekBackwardKey", tr("Jump Backward (keyframe)"), K(Qt::SHIFT | Qt::Key_Left), [this] { seekBy(-m_settings.seekMediumMs, false); });
    addCommand("play.seekStart", tr("Jump to Beginning"), K(Qt::Key_Home), [this] { m_core->seek(0.0); });

    m_repeatGroup = new QActionGroup(this);
    m_repeatGroup->setExclusionPolicy(QActionGroup::ExclusionPolicy::ExclusiveOptional);
    QAction* repeatFile = addCommand("play.repeatFile", tr("&File"), K(), [this] {
        m_settings.repeat = m_settings.repeat == Settings::RepeatFile ? Settings::RepeatOff : Settings::RepeatFile;
    }, true);
    QAction* repeatPlaylist = addCommand("play.repeatPlaylist", tr("&Playlist"), K(), [this] {
        m_settings.repeat = m_settings.repeat == Settings::RepeatPlaylist ? Settings::RepeatOff : Settings::RepeatPlaylist;
    }, true);
    m_repeatGroup->addAction(repeatFile);
    m_repeatGroup->addAction(repeatPlaylist);
    repeatFile->setChecked(m_settings.repeat == Settings::RepeatFile);
    repeatPlaylist->setChecked(m_settings.repeat == Settings::RepeatPlaylist);

    addCommand("volume.up", tr("&Up"), K(Qt::Key_Up), [this] { setVolume(m_settings.volume + m_settings.volumeStep); });
    addCommand("volume.down", tr("&Down"), K(Qt::Key_Down), [this] { setVolume(m_settings.volume - m_settings.volumeStep); });
    addCommand("volume.mute", tr("&Mute"), K(Qt::CTRL | Qt::Key_M), [this] { setMuted(!m_settings.muted); }, true);

    addCommand("stream.audioNext", tr("Next Audio Track"), K(Qt::Key_A), [this] { cycleAudioTrack(1); });
    addCommand("stream.audioPrev", tr("Previous Audio Track"), K(Qt::SHIFT | Qt::Key_A), [this] { cycleAudioTrack(-1); });
    addCommand("stream.subNext", tr("Next Subtitle Track"), K(Qt::Key_S), [this] { cycleSubtitleTrack(1); });
    addCommand("stream.subPrev", tr("Previous Subtitle Track"), K(Qt::SHIFT | Qt::Key_S), [this] { cycleSubtitleTrack(-1); });
    addCommand("stream.subOnOff", tr("Subtitles On/Off"), K(Qt::Key_W), [this] { toggleSubtitles(); });
    addCommand("sub.delayDec", tr("Subtitle Delay -"), K(Qt::Key_F1), [this] { changeSubtitleDelay(-500); });
    addCommand("sub.delayInc", tr("Subtitle Delay +"), K(Qt::Key_F2), [this] { changeSubtitleDelay(500); });
    addCommand("sub.gotoPrev", tr("Go to Previous Subtitle"), K(Qt::Key_Y), [this] { m_core->stepSubtitle(-1); });
    addCommand("sub.gotoNext", tr("Go to Next Subtitle"), K(Qt::Key_U), [this] { m_core->stepSubtitle(1); });

    static const struct {
        const char* id;
        const char* text;
        int value;
    } afterPlayback[] = {
        { "after.doNothing", QT_TR_NOOP("Do no&thing"), Settings::DoNothing },
        { "after.playNext", QT_TR_NOOP("Play &next file in the folder"), Settings::PlayNextInFolder },
        { "after.exit", QT_TR_NOOP("&Exit"), Settings::Exit },
        { "after.monitorOff", QT_TR_NOOP("Turn off the &monitor"), Settings::MonitorOff },
        { "after.standBy", QT_TR_NOOP("&Stand By"), Settings::Standby },
        { "after.hibernate", QT_TR_NOOP("&Hibernate"), Settings::Hibernate },
        { "after.shutdown", QT_TR_NOOP("Shut&down"), Settings::Shutdown },
        { "after.logOff", QT_TR_NOOP("Log &Off"), Settings::LogOff },
        { "after.lock", QT_TR_NOOP("&Lock"), Settings::Lock },
    };
    m_afterPlaybackGroup = new QActionGroup(this);
    for (const auto& entry : afterPlayback) {
        const int value = entry.value;
        QAction* action = addCommand(entry.id, tr(entry.text), K(), [this, value] { m_settings.afterPlayback = value; }, true);
        action->setChecked(m_settings.afterPlayback == value);
        m_afterPlaybackGroup->addAction(action);
    }

    // Navigate
    addCommand("navigate.previous", tr("&Previous"), K(Qt::Key_PageUp), [this] { navigate(-1); });
    addCommand("navigate.next", tr("&Next"), K(Qt::Key_PageDown), [this] { navigate(1); });
    addCommand("navigate.previousFile", tr("Previous File"), K(Qt::CTRL | Qt::Key_PageUp), [this] { navigateFile(-1); });
    addCommand("navigate.nextFile", tr("Next File"), K(Qt::CTRL | Qt::Key_PageDown), [this] { navigateFile(1); });
    addCommand("navigate.goto", tr("&Go To..."), K(Qt::CTRL | Qt::Key_G), [this] { goTo(); });

    // Favorites
    addCommand("favorites.add", tr("&Add to Favorites"), K(Qt::SHIFT | Qt::Key_Q), [this] {
        if (!m_core->isOpen()) {
            return;
        }
        m_settings.favorites << QStringLiteral("%1;%2").arg(m_core->position(), 0, 'f', 1).arg(m_currentUrl);
        osd(tr("Added to favorites"));
    });
    addCommand("favorites.organize", tr("&Organize Favorites..."), K(), [this] { organizeFavorites(); });

    // Help
    addCommand("help.homePage", tr("&Home Page"), K(), [] { QDesktopServices::openUrl(QUrl(QStringLiteral("https://mpc-hc.org/"))); });
    addCommand("help.commandLine", tr("&Command Line Switches"), K(), [this] {
        QMessageBox box(QMessageBox::Information, tr("Command Line Switches"), QString(), QMessageBox::Ok, this);
        box.setText(QStringLiteral("<pre>%1</pre>").arg(m_commandLineHelp.toHtmlEscaped()));
        box.exec();
    });
    addCommand("help.about", tr("&About..."), K(), [this] { showAbout(); });

    command("view.seekBar")->setChecked(m_settings.showSeekBar);
    command("view.controls")->setChecked(m_settings.showControls);
    command("view.statistics")->setChecked(m_settings.showStatistics);
    command("view.information")->setChecked(m_settings.showInformation);
    command("view.subresync")->setChecked(m_settings.showSubresync);
    command("view.status")->setChecked(m_settings.showStatus);
    command("view.playlist")->setChecked(m_settings.showPlaylist);
    command("volume.mute")->setChecked(m_settings.muted);

    // Let macOS place these in the application menu.
    command("file.exit")->setMenuRole(QAction::QuitRole);
    command("view.options")->setMenuRole(QAction::PreferencesRole);
    command("help.about")->setMenuRole(QAction::AboutRole);
}

void MainWindow::createMenus()
{
    const auto cmd = [this](const char* id) { return command(QString::fromLatin1(id)); };

    m_fileMenu = menuBar()->addMenu(tr("&File"));
    m_fileMenu->addAction(cmd("file.quickOpen"));
    m_fileMenu->addSeparator();
    m_fileMenu->addAction(cmd("file.open"));
    m_fileMenu->addAction(cmd("file.openDisc"));
    m_fileMenu->addAction(cmd("file.openDevice"));
    m_fileMenu->addAction(cmd("file.openDirectory"));
    m_recentMenu = m_fileMenu->addMenu(tr("Recent &Files"));
    connect(m_recentMenu, &QMenu::aboutToShow, this, &MainWindow::fillRecentMenu);
    m_fileMenu->addAction(cmd("file.close"));
    m_fileMenu->addSeparator();
    m_fileMenu->addAction(cmd("file.saveCopy"));
    m_fileMenu->addAction(cmd("file.saveImage"));
    m_fileMenu->addAction(cmd("file.saveImageAuto"));
    m_fileMenu->addAction(cmd("file.saveThumbnails"));
    m_fileMenu->addSeparator();
    QMenu* subtitles = m_fileMenu->addMenu(tr("S&ubtitles"));
    subtitles->addAction(cmd("file.loadSubtitles"));
    subtitles->addAction(cmd("file.saveSubtitles"));
    subtitles->addAction(cmd("file.downloadSubtitles"));
    m_fileMenu->addSeparator();
    m_fileMenu->addAction(cmd("file.properties"));
    m_fileMenu->addSeparator();
    m_fileMenu->addAction(cmd("file.exit"));

    m_viewMenu = menuBar()->addMenu(tr("&View"));
    m_viewMenu->addAction(cmd("view.seekBar"));
    m_viewMenu->addAction(cmd("view.controls"));
    m_viewMenu->addAction(cmd("view.information"));
    m_viewMenu->addAction(cmd("view.statistics"));
    m_viewMenu->addAction(cmd("view.status"));
    m_viewMenu->addAction(cmd("view.subresync"));
    m_viewMenu->addAction(cmd("view.edl"));
    m_viewMenu->addAction(cmd("view.playlist"));
    QMenu* presets = m_viewMenu->addMenu(tr("&Presets..."));
    presets->addAction(cmd("view.presetMinimal"));
    presets->addAction(cmd("view.presetCompact"));
    presets->addAction(cmd("view.presetNormal"));
    m_viewMenu->addSeparator();
    m_viewMenu->addAction(cmd("view.fullscreen"));
    QMenu* zoomMenu = m_viewMenu->addMenu(tr("&Zoom"));
    zoomMenu->addAction(cmd("view.zoom50"));
    zoomMenu->addAction(cmd("view.zoom100"));
    zoomMenu->addAction(cmd("view.zoom200"));
    zoomMenu->addAction(cmd("view.zoomAutoFit"));
    m_viewMenu->addSeparator();
    QMenu* renderer = m_viewMenu->addMenu(tr("R&enderer Settings"));
    renderer->addAction(cmd("view.osdTime"));
    renderer->addAction(cmd("view.osdFileName"));
    renderer->addSeparator();
    renderer->addMenu(tr("&Output Range"))->addActions(m_rangeGroup->actions());
    renderer->addMenu(tr("Resizer"))->addActions(m_resizerGroup->actions());
    renderer->addMenu(tr("Deinterlacing"))->addActions(m_deinterlaceGroup->actions());
    QMenu* colorMenu = renderer->addMenu(tr("Color"));
    for (const char* id : { "color.brightnessInc", "color.brightnessDec", "color.contrastInc", "color.contrastDec",
                            "color.hueInc", "color.hueDec", "color.saturationInc", "color.saturationDec" }) {
        colorMenu->addAction(cmd(id));
    }
    colorMenu->addSeparator();
    colorMenu->addAction(cmd("color.reset"));
    QMenu* videoFrame = m_viewMenu->addMenu(tr("Video &Frame"));
    videoFrame->addActions(m_frameModeGroup->actions());
    videoFrame->addSeparator();
    QMenu* aspect = videoFrame->addMenu(tr("&Aspect Ratio"));
    aspect->addActions(m_aspectGroup->actions());
    QMenu* panScan = m_viewMenu->addMenu(tr("Pa&n && Scan"));
    for (const char* id : { "view.pnsIncSize", "view.pnsDecSize", "view.pnsIncWidth", "view.pnsDecWidth",
                            "view.pnsIncHeight", "view.pnsDecHeight" }) {
        panScan->addAction(cmd(id));
    }
    panScan->addSeparator();
    for (const char* id : { "view.pnsRight", "view.pnsLeft", "view.pnsUp", "view.pnsDown" }) {
        panScan->addAction(cmd(id));
    }
    panScan->addSeparator();
    panScan->addAction(cmd("view.pnsRotateCw"));
    panScan->addAction(cmd("view.pnsRotateCcw"));
    panScan->addSeparator();
    panScan->addAction(cmd("view.pnsReset"));
    m_viewMenu->addSeparator();
    m_viewMenu->addAction(cmd("view.onTop"));
    m_viewMenu->addAction(cmd("view.options"));

    m_playMenu = menuBar()->addMenu(tr("&Play"));
    m_playMenu->addAction(cmd("play.playPause"));
    m_playMenu->addAction(cmd("play.stop"));
    m_playMenu->addAction(cmd("play.frameStep"));
    m_playMenu->addAction(cmd("play.frameStepBack"));
    QMenu* repeat = m_playMenu->addMenu(tr("&Repeat"));
    repeat->addActions(m_repeatGroup->actions());
    m_playMenu->addSeparator();
    m_playMenu->addAction(cmd("play.decRate"));
    m_playMenu->addAction(cmd("play.incRate"));
    m_playMenu->addAction(cmd("play.resetRate"));
    m_playMenu->addSeparator();
    m_audioMenu = m_playMenu->addMenu(tr("&Audio Track"));
    connect(m_audioMenu, &QMenu::aboutToShow, this, &MainWindow::fillAudioMenu);
    m_subtitleMenu = m_playMenu->addMenu(tr("Su&btitle Track"));
    connect(m_subtitleMenu, &QMenu::aboutToShow, this, &MainWindow::fillSubtitleMenu);
    m_playMenu->addSeparator();
    QMenu* volume = m_playMenu->addMenu(tr("&Volume"));
    volume->addAction(cmd("volume.up"));
    volume->addAction(cmd("volume.down"));
    volume->addAction(cmd("volume.mute"));
    volume->addSeparator();
    volume->addAction(cmd("audio.normalize"));
    volume->addAction(cmd("audio.boostInc"));
    volume->addAction(cmd("audio.boostDec"));
    volume->addAction(cmd("audio.customMapping"));
    m_shaderMenu = m_playMenu->addMenu(tr("S&haders"));
    connect(m_shaderMenu, &QMenu::aboutToShow, this, &MainWindow::updateShaderMenu);
    updateShaderMenu();
    QMenu* enhancement = m_playMenu->addMenu(tr("Enhancement"));
    enhancement->addAction(cmd("enhance.toggle"));
    enhancement->addSeparator();
    enhancement->addAction(cmd("enhance.upscale"));
    enhancement->addMenu(tr("Sharpening"))->addActions(m_sharpenGroup->actions());
    enhancement->addMenu(tr("Noise Reduction"))->addActions(m_denoiseGroup->actions());
    enhancement->addMenu(tr("Smooth Motion"))->addActions(m_motionGroup->actions());
    if (AppleFrameProcessor::isAvailable()) {
        enhancement->addSeparator();
        enhancement->addAction(cmd("enhance.neural"));
    }
    QMenu* afterPlayback = m_playMenu->addMenu(tr("Af&ter Playback"));
    afterPlayback->addActions(m_afterPlaybackGroup->actions());

    m_navigateMenu = menuBar()->addMenu(tr("&Navigate"));
    m_navigateMenu->addAction(cmd("navigate.previous"));
    m_navigateMenu->addAction(cmd("navigate.next"));
    m_navigateMenu->addAction(cmd("navigate.goto"));
    m_navigateMenu->addSeparator();
    m_navigateMenu->addAction(cmd("play.seekBackwardMedium"));
    m_navigateMenu->addAction(cmd("play.seekForwardMedium"));
    m_navigateMenu->addAction(cmd("play.seekBackwardKey"));
    m_navigateMenu->addAction(cmd("play.seekForwardKey"));
    m_navigateMenu->addSeparator();
    m_chapterMenu = m_navigateMenu->addMenu(tr("&Chapters"));
    connect(m_chapterMenu, &QMenu::aboutToShow, this, &MainWindow::fillChapterMenu);

    m_favoritesMenu = menuBar()->addMenu(tr("F&avorites"));
    connect(m_favoritesMenu, &QMenu::aboutToShow, this, &MainWindow::fillFavoritesMenu);
    fillFavoritesMenu();

    m_helpMenu = menuBar()->addMenu(tr("&Help"));
    m_helpMenu->addAction(cmd("help.homePage"));
    m_helpMenu->addAction(cmd("help.commandLine"));
    m_helpMenu->addSeparator();
    m_helpMenu->addAction(cmd("help.about"));

    // Placeholders so that the dynamic menus are never empty (an empty
    // submenu is not shown at all on some platforms).
    fillRecentMenu();
    fillAudioMenu();
    fillSubtitleMenu();
    fillChapterMenu();
}

// ---------------------------------------------------------------------------
// Dynamic menus
// ---------------------------------------------------------------------------

void MainWindow::fillRecentMenu()
{
    m_recentMenu->clear();
    for (const QString& url : m_settings.recentFiles) {
        m_recentMenu->addAction(PlaylistWidget::displayName(url), this, [this, url] { openFiles({ url }); })->setToolTip(url);
    }
    if (m_settings.recentFiles.isEmpty()) {
        m_recentMenu->addAction(tr("(empty)"))->setEnabled(false);
    } else {
        m_recentMenu->addSeparator();
        m_recentMenu->addAction(tr("&Clear list"), this, [this] { m_settings.recentFiles.clear(); });
    }
}

void MainWindow::fillAudioMenu()
{
    m_audioMenu->clear();
    const QList<TrackInfo>& tracks = m_core->audioTracks();
    for (int i = 0; i < tracks.size(); i++) {
        QAction* action = m_audioMenu->addAction(tracks[i].displayName(), this, [this, i] { m_core->selectAudioTrack(i); });
        action->setCheckable(true);
        action->setChecked(i == m_core->currentAudioTrack());
    }
    if (tracks.isEmpty()) {
        m_audioMenu->addAction(tr("(none)"))->setEnabled(false);
    }
}

void MainWindow::fillSubtitleMenu()
{
    m_subtitleMenu->clear();
    const QList<TrackInfo>& tracks = m_core->subtitleTracks();
    QAction* off = m_subtitleMenu->addAction(tr("&No subtitles"), this, [this] {
        m_core->selectSubtitleTrack(-1);
        m_video->update();
    });
    off->setCheckable(true);
    off->setChecked(m_core->currentSubtitleTrack() < 0);
    off->setEnabled(m_core->isOpen());
    if (!tracks.isEmpty()) {
        m_subtitleMenu->addSeparator();
    }
    for (int i = 0; i < tracks.size(); i++) {
        QAction* action = m_subtitleMenu->addAction(tracks[i].displayName(), this, [this, i] {
            m_core->selectSubtitleTrack(i);
            m_video->update();
        });
        action->setCheckable(true);
        action->setChecked(i == m_core->currentSubtitleTrack());
    }
}

void MainWindow::fillChapterMenu()
{
    m_chapterMenu->clear();
    const QList<ChapterInfo>& chapters = m_core->chapters();
    const double position = m_core->position();
    for (int i = 0; i < chapters.size(); i++) {
        const double start = chapters[i].start;
        const QString text = QStringLiteral("%1  %2").arg(SeekBar::formatTime(start), chapters[i].title);
        QAction* action = m_chapterMenu->addAction(text, this, [this, start] { m_core->seek(start); });
        action->setCheckable(true);
        const double end = i + 1 < chapters.size() ? chapters[i + 1].start : m_core->duration() + 1.0;
        action->setChecked(position >= start && position < end);
    }
    if (chapters.isEmpty()) {
        m_chapterMenu->addAction(tr("(none)"))->setEnabled(false);
    }
}

void MainWindow::fillFavoritesMenu()
{
    m_favoritesMenu->clear();
    m_favoritesMenu->addAction(command(QStringLiteral("favorites.add")));
    m_favoritesMenu->addAction(command(QStringLiteral("favorites.organize")));
    if (!m_settings.favorites.isEmpty()) {
        m_favoritesMenu->addSeparator();
    }
    for (const QString& entry : m_settings.favorites) {
        const int separator = entry.indexOf(QLatin1Char(';'));
        if (separator < 0) {
            continue;
        }
        const double position = entry.left(separator).toDouble();
        const QString url = entry.mid(separator + 1);
        const QString text = QStringLiteral("%1 [%2]").arg(PlaylistWidget::displayName(url), SeekBar::formatTime(position));
        m_favoritesMenu->addAction(text, this, [this, url, position] {
            m_playlist->setItems({ url });
            playIndex(0, position);
        });
    }
}

// ---------------------------------------------------------------------------
// File handling
// ---------------------------------------------------------------------------

QStringList MainWindow::expandPaths(const QStringList& paths) const
{
    QStringList result;
    QCollator collator;
    collator.setNumericMode(true);
    collator.setCaseSensitivity(Qt::CaseInsensitive);

    for (const QString& original : paths) {
        if (isUrl(original)) {
            result << original;
            continue;
        }
        const QString path = toLocalPath(original);
        const QFileInfo info(path);
        if (info.isDir()) {
            QStringList files;
            const QFileInfoList entries = QDir(path).entryInfoList(QDir::Files);
            for (const QFileInfo& entry : entries) {
                if (mediaExtensions().contains(entry.suffix().toLower())) {
                    files << entry.absoluteFilePath();
                }
            }
            std::sort(files.begin(), files.end(), [&collator](const QString & a, const QString & b) {
                return collator.compare(a, b) < 0;
            });
            result << files;
        } else {
            result << (info.exists() ? info.absoluteFilePath() : path);
        }
    }
    return result;
}

void MainWindow::openFiles(const QStringList& paths, bool append)
{
    if (paths.isEmpty()) {
        return;
    }
    // A single subtitle file dropped onto a playing video is loaded into it.
    if (m_core->isOpen() && paths.size() == 1 && !isUrl(paths.first())
            && subtitleExtensions().contains(QFileInfo(toLocalPath(paths.first())).suffix().toLower())) {
        if (m_core->loadSubtitleFile(toLocalPath(paths.first()))) {
            osd(tr("Subtitles loaded"));
            m_video->update();
        } else {
            showMessage(tr("Failed to load subtitles"));
        }
        return;
    }
    if (paths.size() == 1 && !isUrl(paths.first()) && PlaylistWidget::isPlaylistFile(toLocalPath(paths.first()))) {
        if (m_playlist->loadPlaylist(toLocalPath(paths.first())) && m_playlist->count() > 0) {
            playIndex(0);
        }
        return;
    }

    const QStringList files = expandPaths(paths);
    if (files.isEmpty()) {
        return;
    }
    if (append && m_playlist->count() > 0) {
        const int first = m_playlist->count();
        m_playlist->addItems(files);
        if (!m_core->isOpen() && m_core->state() != PlayerCore::Opening) {
            playIndex(first);
        }
        return;
    }
    m_playlist->setItems(files);
    playIndex(0);
}

void MainWindow::playIndex(int index, double startPosition)
{
    const QString url = m_playlist->urlAt(index);
    if (url.isEmpty()) {
        return;
    }
    m_playlist->setCurrentIndex(index);
    openUrl(url, startPosition);
}

void MainWindow::openUrl(const QString& url, double startPosition)
{
    rememberPosition();

    PlayerCore::OpenOptions options;
    options.hwDecoding = m_settings.hwDecoding;
    options.subtitlesEnabled = m_settings.subtitlesEnabled;
    options.autoloadSubtitles = m_settings.autoloadSubtitles;
    options.audioLanguages = Settings::splitLanguages(m_settings.audioLanguages);
    options.subtitleLanguages = Settings::splitLanguages(m_settings.subtitleLanguages);
    options.subtitleEncoding = m_settings.subtitleEncoding.toLatin1();
    options.subtitleStyle = m_settings.subtitleStyleHeader();
    if (startPosition >= 0.0) {
        options.startPosition = startPosition;
    } else if (m_startOptions.startPosition > 0.0) {
        options.startPosition = m_startOptions.startPosition;
        m_startOptions.startPosition = 0.0;
    } else if (m_settings.rememberPosition) {
        options.startPosition = m_settings.positions.value(url).toDouble();
    }

    // Capture devices are opened through libavdevice.
    QString source = url;
    if (DeviceDialog::isDeviceUrl(url)) {
        options.startPosition = 0.0;
        if (!DeviceDialog::parseUrl(url, options.inputFormat, source, options.inputOptions)) {
            showMessage(tr("Invalid device address"));
            return;
        }
    }

    m_currentUrl = url;
    m_video->resetPanScan();
    m_core->open(source, options);
    m_core->setVolume(std::pow(m_settings.volume / 100.0, 2.0));
    m_core->setMuted(m_settings.muted);
    updateTitle();
}

void MainWindow::closeMedia()
{
    rememberPosition();
    m_core->close();
    m_currentUrl.clear();
    m_edl->setMediaFile(QString());
    m_playlist->setCurrentIndex(-1);
    m_seekBar->setDuration(0.0);
    m_seekBar->setChapters({});
    m_seekBar->setSeekable(false);
    updateTitle();
    updateInfoPanel();
    updateUi();
}

void MainWindow::rememberPosition()
{
    if (!m_core->isOpen() || m_currentUrl.isEmpty() || !m_settings.rememberPosition) {
        return;
    }
    const double position = m_core->position();
    const double duration = m_core->duration();
    if (duration > 60.0 && position > 5.0 && position < duration - 5.0) {
        if (m_settings.positions.size() > 200) {
            m_settings.positions.erase(m_settings.positions.begin());
        }
        m_settings.positions.insert(m_currentUrl, position);
    } else {
        m_settings.positions.remove(m_currentUrl);
    }
}

void MainWindow::quickOpen()
{
    const QString directory = m_currentUrl.isEmpty() || isUrl(m_currentUrl) ? QString() : QFileInfo(m_currentUrl).path();
    const QStringList files = QFileDialog::getOpenFileNames(this, tr("Open"), directory, fileDialogFilter());
    openFiles(files);
}

void MainWindow::openFileOrUrl()
{
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Open"));
    auto* layout = new QVBoxLayout(&dialog);
    layout->addWidget(new QLabel(tr("Type the address of a movie or audio file (on the Internet or your computer) "
                                    "and the player will open it for you."), &dialog));
    auto* row = new QHBoxLayout;
    auto* edit = new QLineEdit(&dialog);
    edit->setMinimumWidth(420);
    edit->setText(m_settings.recentFiles.value(0));
    edit->selectAll();
    auto* browse = new QPushButton(tr("&Browse..."), &dialog);
    row->addWidget(new QLabel(tr("Open:"), &dialog));
    row->addWidget(edit, 1);
    row->addWidget(browse);
    layout->addLayout(row);
    auto* appendBox = new QCheckBox(tr("Add to playlist without opening"), &dialog);
    layout->addWidget(appendBox);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(browse, &QPushButton::clicked, &dialog, [&] {
        const QString file = QFileDialog::getOpenFileName(&dialog, tr("Open"), QString(), fileDialogFilter());
        if (!file.isEmpty()) {
            edit->setText(file);
        }
    });

    if (dialog.exec() != QDialog::Accepted || edit->text().trimmed().isEmpty()) {
        return;
    }
    const QString target = edit->text().trimmed();
    if (appendBox->isChecked()) {
        m_playlist->addItems(expandPaths({ target }));
    } else {
        openFiles({ target });
    }
}

void MainWindow::openDirectory()
{
    const QString directory = QFileDialog::getExistingDirectory(this, tr("Open Directory"));
    if (!directory.isEmpty()) {
        openFiles({ directory });
    }
}

void MainWindow::loadSubtitles()
{
    if (!m_core->isOpen()) {
        return;
    }
    QStringList patterns;
    for (const QString& extension : subtitleExtensions()) {
        patterns << QStringLiteral("*.") + extension;
    }
    const QString directory = isUrl(m_currentUrl) ? QString() : QFileInfo(m_currentUrl).path();
    const QString file = QFileDialog::getOpenFileName(this, tr("Load Subtitles"), directory,
                                                      tr("Subtitle files (%1);;All files (*)").arg(patterns.join(QLatin1Char(' '))));
    if (file.isEmpty()) {
        return;
    }
    if (m_core->loadSubtitleFile(file)) {
        m_settings.subtitlesEnabled = true;
        osd(tr("Subtitles loaded"));
        m_video->update();
    } else {
        QMessageBox::warning(this, tr("Load Subtitles"), tr("The subtitle file could not be loaded."));
    }
}

void MainWindow::saveImage(bool automatic)
{
    const QImage image = m_video->currentImage();
    if (image.isNull()) {
        return;
    }
    QString timestamp = SeekBar::formatTime(m_core->position());
    timestamp.replace(QLatin1Char(':'), QLatin1Char('.'));
    const QString baseName = QStringLiteral("%1_snapshot_%2").arg(PlaylistWidget::displayName(m_currentUrl), timestamp);

    QString path;
    if (automatic) {
        QString directory = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
        if (directory.isEmpty()) {
            directory = QDir::homePath();
        }
        path = QDir(directory).filePath(baseName + QStringLiteral(".jpg"));
    } else {
        QSettings settings;
        const QString directory = settings.value("history/snapshotDirectory",
                                                 QStandardPaths::writableLocation(QStandardPaths::PicturesLocation)).toString();
        path = QFileDialog::getSaveFileName(this, tr("Save Image"), QDir(directory).filePath(baseName + QStringLiteral(".jpg")),
                                            tr("JPEG (*.jpg);;PNG (*.png);;BMP (*.bmp)"));
        if (path.isEmpty()) {
            return;
        }
        settings.setValue("history/snapshotDirectory", QFileInfo(path).path());
    }
    if (image.save(path, nullptr, 95)) {
        osd(tr("Image saved: %1").arg(QFileInfo(path).fileName()));
    } else {
        showMessage(tr("Failed to save the image"));
    }
}

void MainWindow::showProperties()
{
    if (!m_core->isOpen()) {
        return;
    }
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Properties"));
    auto* layout = new QVBoxLayout(&dialog);
    auto* text = new QPlainTextEdit(&dialog);
    text->setReadOnly(true);
    text->setLineWrapMode(QPlainTextEdit::NoWrap);
    text->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    text->setPlainText(m_core->mediaInfo());
    layout->addWidget(text);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    dialog.resize(680, 520);
    dialog.exec();
}

void MainWindow::playAdjacentFile(int direction)
{
    if (m_currentUrl.isEmpty() || isUrl(m_currentUrl)) {
        return;
    }
    const QFileInfo current(toLocalPath(m_currentUrl));
    const QStringList files = expandPaths({ current.path() });
    const int index = int(files.indexOf(current.absoluteFilePath()));
    const int next = index + direction;
    if (index < 0 || next < 0 || next >= files.size()) {
        return;
    }
    m_playlist->setItems({ files[next] });
    playIndex(0);
}

// ---------------------------------------------------------------------------
// Playback
// ---------------------------------------------------------------------------

void MainWindow::onMediaOpened()
{
    m_seekBar->setDuration(m_core->duration());
    m_seekBar->setSeekable(m_core->isSeekable());
    QList<double> chapters;
    for (const ChapterInfo& chapter : m_core->chapters()) {
        chapters << chapter.start;
    }
    m_seekBar->setChapters(chapters);

    m_edl->setMediaFile(isUrl(m_currentUrl) ? QString() : toLocalPath(m_currentUrl));

    if (m_settings.keepHistory && !DeviceDialog::isDeviceUrl(m_currentUrl)) {
        m_settings.recentFiles.removeAll(m_currentUrl);
        m_settings.recentFiles.prepend(m_currentUrl);
        while (m_settings.recentFiles.size() > 20) {
            m_settings.recentFiles.removeLast();
        }
    }

    // The motion filter depends on the frame rate and size of the video.
    applyEnhancement();
    updateTitle();
    updateInfoPanel();
    if (m_core->hasVideo()) {
        if (m_pendingFullscreen || m_settings.launchFullscreen) {
            m_pendingFullscreen = false;
            if (!isFullScreen()) {
                toggleFullscreen();
            }
        } else {
            applyAutoZoom();
        }
    }
    updateUi();
}

void MainWindow::onOpenFailed(const QString& message)
{
    const QString name = PlaylistWidget::displayName(m_currentUrl);
    m_currentUrl.clear();
    updateTitle();
    showMessage(tr("Failed to open %1: %2").arg(name, message));
    QMessageBox::warning(this, tr("Open"), tr("Failed to open the file.\n\n%1\n\n%2").arg(name, message));
}

void MainWindow::onEndOfFile()
{
    if (!m_core->isOpen()) {
        return;
    }
    if (m_settings.repeat == Settings::RepeatFile) {
        m_core->seek(0.0);
        m_core->play();
        return;
    }
    const int next = m_playlist->nextIndex(m_settings.repeat == Settings::RepeatPlaylist);
    if (next >= 0) {
        playIndex(next);
        return;
    }
    if (m_startOptions.closeAfterPlayback || m_settings.afterPlayback == Settings::Exit) {
        close();
    } else if (m_settings.afterPlayback == Settings::PlayNextInFolder) {
        playAdjacentFile(1);
    } else if (m_settings.afterPlayback > Settings::Exit) {
        // System actions apply once, then the setting falls back.
        static const PowerActions::Action actions[] = {
            PowerActions::MonitorOff, PowerActions::Standby, PowerActions::Hibernate,
            PowerActions::Shutdown, PowerActions::LogOff, PowerActions::Lock
        };
        const PowerActions::Action action = actions[m_settings.afterPlayback - Settings::MonitorOff];
        m_settings.afterPlayback = Settings::DoNothing;
        command(QStringLiteral("after.doNothing"))->setChecked(true);
        if (action == PowerActions::Shutdown || action == PowerActions::LogOff) {
            m_settings.save();
        }
        if (!PowerActions::perform(action)) {
            showMessage(tr("The system action could not be started"));
        }
    }
}

void MainWindow::onStateChanged(PlayerCore::State state)
{
    {
        const QSignalBlocker blockPlay(m_playButton);
        const QSignalBlocker blockPause(m_pauseButton);
        const QSignalBlocker blockStop(m_stopButton);
        m_playButton->setChecked(state == PlayerCore::Playing);
        m_pauseButton->setChecked(state == PlayerCore::Paused);
        m_stopButton->setChecked(state == PlayerCore::Stopped);
    }
    m_sleepInhibitor.setActive(state == PlayerCore::Playing && m_core->hasVideo());
    updateUi();
}

void MainWindow::seekBy(int milliseconds, bool accurate)
{
    if (m_core->isOpen()) {
        m_core->seekRelative(milliseconds / 1000.0, accurate);
    }
}

// Previous / next chapter; falls back to the previous / next file.
void MainWindow::navigate(int direction)
{
    if (!m_core->isOpen()) {
        return;
    }
    const QList<ChapterInfo>& chapters = m_core->chapters();
    const double position = m_core->position();
    if (!chapters.isEmpty()) {
        if (direction > 0) {
            for (const ChapterInfo& chapter : chapters) {
                if (chapter.start > position + 0.5) {
                    m_core->seek(chapter.start);
                    osd(chapter.title);
                    return;
                }
            }
        } else {
            int current = -1;
            for (int i = 0; i < chapters.size(); i++) {
                if (chapters[i].start <= position + 0.001) {
                    current = i;
                }
            }
            if (current >= 0 && position - chapters[current].start < 3.0) {
                current--;
            }
            if (current >= 0) {
                m_core->seek(chapters[current].start);
                osd(chapters[current].title);
                return;
            }
        }
    }
    navigateFile(direction);
}

void MainWindow::navigateFile(int direction)
{
    if (m_playlist->count() > 1) {
        const int index = direction > 0 ? m_playlist->nextIndex(true) : m_playlist->previousIndex(true);
        if (index >= 0) {
            playIndex(index);
        }
    } else {
        playAdjacentFile(direction);
    }
}

void MainWindow::goTo()
{
    if (!m_core->isOpen() || !m_core->isSeekable()) {
        return;
    }
    bool ok = false;
    const QString text = QInputDialog::getText(this, tr("Go To..."), tr("Time (hh:mm:ss.ms):"), QLineEdit::Normal,
                                               SeekBar::formatTime(m_core->position(), true), &ok);
    double seconds = 0.0;
    if (ok && parseTime(text, seconds)) {
        m_core->seek(seconds);
    }
}

void MainWindow::changeSpeed(int direction)
{
    double speed = m_core->speed();
    if (direction == 0) {
        speed = 1.0;
    } else if (m_settings.speedStep <= 0) {
        speed = direction > 0 ? speed * 2.0 : speed / 2.0;
    } else {
        speed += direction * m_settings.speedStep / 100.0;
    }
    speed = std::clamp(speed, 0.125, 8.0);
    m_core->setSpeed(speed);
    osd(tr("Speed: %1x").arg(m_core->speed(), 0, 'f', 2));
}

void MainWindow::setVolume(int volume, bool showOsd)
{
    volume = std::clamp(volume, 0, 100);
    m_settings.volume = volume;
    if (m_volumeSlider->value() != volume) {
        m_volumeSlider->setValue(volume);
    }
    // Perceptually more even than a linear gain.
    m_core->setVolume(std::pow(volume / 100.0, 2.0));
    if (showOsd) {
        osd(tr("Volume: %1%").arg(volume));
    }
}

void MainWindow::setMuted(bool muted)
{
    m_settings.muted = muted;
    m_core->setMuted(muted);
    if (QAction* action = command(QStringLiteral("volume.mute"))) {
        action->setChecked(muted);
    }
    if (m_muteButton && !m_commands.isEmpty()) {
        updateIcons();
    }
}

void MainWindow::changeAudioDelay(int milliseconds)
{
    const double delay = m_core->audioDelay() + milliseconds / 1000.0;
    m_core->setAudioDelay(delay);
    osd(tr("Audio delay: %1 ms").arg(int(std::lround(delay * 1000.0))));
}

void MainWindow::changeSubtitleDelay(int milliseconds)
{
    const double delay = m_core->subtitleDelay() + milliseconds / 1000.0;
    m_core->setSubtitleDelay(delay);
    m_video->update();
    osd(tr("Subtitle delay: %1 ms").arg(int(std::lround(delay * 1000.0))));
}

void MainWindow::cycleAudioTrack(int direction)
{
    const int count = int(m_core->audioTracks().size());
    if (count < 2) {
        return;
    }
    const int index = (m_core->currentAudioTrack() + direction + count) % count;
    m_core->selectAudioTrack(index);
    osd(tr("Audio: %1").arg(m_core->audioTracks()[index].displayName()));
}

void MainWindow::cycleSubtitleTrack(int direction)
{
    const int count = int(m_core->subtitleTracks().size());
    if (count == 0) {
        return;
    }
    // -1 (off) takes part in the cycle
    int index = m_core->currentSubtitleTrack() + direction;
    if (index >= count) {
        index = -1;
    } else if (index < -1) {
        index = count - 1;
    }
    m_core->selectSubtitleTrack(index);
    m_settings.subtitlesEnabled = index >= 0;
    m_video->update();
    osd(index < 0 ? tr("Subtitles: off") : tr("Subtitles: %1").arg(m_core->subtitleTracks()[index].displayName()));
}

void MainWindow::toggleSubtitles()
{
    if (m_core->subtitleTracks().isEmpty()) {
        return;
    }
    if (m_core->currentSubtitleTrack() >= 0) {
        m_core->selectSubtitleTrack(-1);
        m_settings.subtitlesEnabled = false;
        osd(tr("Subtitles: off"));
    } else {
        m_core->selectSubtitleTrack(0);
        m_settings.subtitlesEnabled = true;
        osd(tr("Subtitles: on"));
    }
    m_video->update();
}

// ---------------------------------------------------------------------------
// View
// ---------------------------------------------------------------------------

void MainWindow::toggleFullscreen()
{
    if (!isFullScreen()) {
        m_playlistWasVisible = m_playlistDock->isVisible();
        m_playlistDock->hide();
#ifndef Q_OS_MACOS
        menuBar()->hide();
#endif
        m_pane->setOverlay(true);
        showFullScreen();
        m_cursorIdle.start();
        m_lastCursorPos = QCursor::pos();
        m_fullscreenTimer.start();
    } else {
        m_fullscreenTimer.stop();
        m_video->unsetCursor();
        showNormal();
#ifndef Q_OS_MACOS
        menuBar()->show();
#endif
        m_pane->setOverlay(false);
        m_playlistDock->setVisible(m_playlistWasVisible);
    }
}

// Auto-hides the mouse pointer and shows the controls when the pointer is
// near the bottom edge of the screen.
void MainWindow::fullscreenTick()
{
    if (!isFullScreen()) {
        return;
    }
    const QPoint global = QCursor::pos();
    if (global != m_lastCursorPos) {
        m_lastCursorPos = global;
        m_cursorIdle.restart();
        m_video->unsetCursor();
    }
    const QPoint local = m_pane->mapFromGlobal(global);
    const bool nearBottom = m_pane->rect().contains(local)
                            && local.y() >= m_pane->height() - std::max(m_pane->panelHeight(), 8) - 4;
    m_pane->setPanelShown(nearBottom || m_seekBar->isDragging());
    if (!nearBottom && m_cursorIdle.elapsed() > 2000 && isActiveWindow() && !QApplication::activePopupWidget()) {
        m_video->setCursor(Qt::BlankCursor);
    }
}

void MainWindow::zoom(double factor)
{
    if (!m_core->isOpen() || !m_core->hasVideo() || isFullScreen() || isMaximized()) {
        return;
    }
    QSize videoSize = m_video->displaySize();
    if (videoSize.isEmpty()) {
        videoSize = m_core->videoSize();
    }
    if (videoSize.isEmpty()) {
        return;
    }
    // 100% maps one video pixel to one device pixel.
    const double dpr = devicePixelRatioF();
    QSizeF wanted = QSizeF(videoSize) * factor / dpr;

    const QRect available = screen() ? screen()->availableGeometry() : QRect(0, 0, 1280, 720);
    const QSize chrome = frameGeometry().size() - m_video->size();
    const QSizeF limit(std::max(160, available.width() - chrome.width()), std::max(90, available.height() - chrome.height()));
    if (wanted.width() > limit.width() || wanted.height() > limit.height()) {
        wanted.scale(limit, Qt::KeepAspectRatio);
    }
    wanted = wanted.expandedTo(QSizeF(m_video->minimumSize()));

    const QSize newSize = size() + (wanted.toSize() - m_video->size());
    resize(newSize);

    // Keep the window on screen.
    QRect frame = frameGeometry();
    if (frame.right() > available.right()) {
        frame.moveRight(available.right());
    }
    if (frame.bottom() > available.bottom()) {
        frame.moveBottom(available.bottom());
    }
    if (frame.left() < available.left()) {
        frame.moveLeft(available.left());
    }
    if (frame.top() < available.top()) {
        frame.moveTop(available.top());
    }
    move(frame.topLeft());
}

void MainWindow::zoomAutoFit()
{
    if (!m_core->isOpen() || !m_core->hasVideo()) {
        return;
    }
    QSize videoSize = m_video->displaySize();
    if (videoSize.isEmpty()) {
        videoSize = m_core->videoSize();
    }
    if (videoSize.isEmpty() || !screen()) {
        return;
    }
    // Fill three quarters of the screen.
    const QRect available = screen()->availableGeometry();
    const double dpr = devicePixelRatioF();
    const double factor = std::min(available.width() * 0.75 * dpr / videoSize.width(),
                                   available.height() * 0.75 * dpr / videoSize.height());
    zoom(factor);
}

void MainWindow::applyAutoZoom()
{
    switch (m_settings.autoZoom) {
        case Settings::Zoom50:
            zoom(0.5);
            break;
        case Settings::Zoom100:
            zoom(1.0);
            break;
        case Settings::Zoom200:
            zoom(2.0);
            break;
        case Settings::ZoomAutoFit:
            zoomAutoFit();
            break;
        default:
            break;
    }
}

void MainWindow::applyPanelVisibility()
{
    m_seekBar->setVisible(m_settings.showSeekBar);
    m_controls->setVisible(m_settings.showControls);
    m_statsLabel->setVisible(m_settings.showStatistics);
    m_infoLabel->setVisible(m_settings.showInformation);
    m_statusRow->setVisible(m_settings.showStatus);
    m_pane->setPanelEnabled(m_settings.showSeekBar || m_settings.showControls || m_settings.showInformation
                            || m_settings.showStatistics || m_settings.showStatus);
    command(QStringLiteral("view.information"))->setChecked(m_settings.showInformation);
    updateInfoPanel();
    command(QStringLiteral("view.seekBar"))->setChecked(m_settings.showSeekBar);
    command(QStringLiteral("view.controls"))->setChecked(m_settings.showControls);
    command(QStringLiteral("view.statistics"))->setChecked(m_settings.showStatistics);
    command(QStringLiteral("view.status"))->setChecked(m_settings.showStatus);
    QTimer::singleShot(0, this, [this] { m_pane->relayout(); });
}

void MainWindow::setViewPreset(int preset)
{
    m_settings.showSeekBar = preset >= 1;
    m_settings.showControls = preset >= 2;
    m_settings.showStatus = preset >= 2;
    m_settings.showStatistics = false;
    m_settings.showInformation = false;
    applyPanelVisibility();
}

void MainWindow::setAlwaysOnTop(bool onTop)
{
    m_settings.alwaysOnTop = onTop;
    command(QStringLiteral("view.onTop"))->setChecked(onTop);
    const bool visible = isVisible();
    setWindowFlag(Qt::WindowStaysOnTopHint, onTop);
    if (visible) {
        show(); // changing window flags hides the window
    }
}

void MainWindow::showOptions()
{
    QList<ShortcutEntry> entries;
    for (const Command& cmd : m_commands) {
        QString text = cmd.action->text();
        text.remove(QLatin1Char('&'));
        entries.append({ cmd.id, text, cmd.action->shortcut(), cmd.defaultKey });
    }
    OptionsDialog dialog(m_settings, entries, this);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    m_settings = dialog.settings();
    m_settings.shortcuts.clear();
    const QList<ShortcutEntry> edited = dialog.shortcuts();
    for (int i = 0; i < edited.size() && i < m_commands.size(); i++) {
        m_commands[i].action->setShortcut(edited[i].current);
        if (edited[i].current != edited[i].defaultKey) {
            m_settings.shortcuts.insert(edited[i].id, edited[i].current.toString(QKeySequence::PortableText));
        }
    }
    m_video->setOsdEnabled(m_settings.showOsd);
    m_core->subtitles()->setFontScale(m_settings.subtitleScale / 100.0);
    m_core->subtitles()->setPosition(m_settings.subtitlePosition);
    applyEngineSettings();
    m_video->update();
    m_settings.save();
}

void MainWindow::showAbout()
{
    const QString text = tr("<h3>MPC-HC %1</h3>"
                            "<p>Media Player Classic - Home Cinema for macOS and Linux.</p>"
                            "<p>Qt %2<br>FFmpeg %3<br>libass %4.%5.%6</p>"
                            "<p>This program is free software licensed under the GNU GPL v3.<br>"
                            "<a href=\"https://mpc-hc.org/\">https://mpc-hc.org/</a></p>")
                         .arg(QApplication::applicationVersion(), QString::fromLatin1(qVersion()),
                              QString::fromUtf8(av_version_info()))
                         .arg(LIBASS_VERSION >> 28)
                         .arg((LIBASS_VERSION >> 20) & 0xff)
                         .arg((LIBASS_VERSION >> 12) & 0xff);
    QMessageBox::about(this, tr("About MPC-HC"), text);
}

// ---------------------------------------------------------------------------
// Status
// ---------------------------------------------------------------------------

void MainWindow::updateUi()
{
    const PlayerCore::State state = m_core->state();
    const bool open = m_core->isOpen();

    if (open) {
        const double position = m_core->position();
        m_seekBar->setPosition(position);
        QString time = SeekBar::formatTime(position);
        if (m_core->duration() > 0.0) {
            time += QStringLiteral(" / ") + SeekBar::formatTime(m_core->duration());
        }
        m_timeLabel->setText(time);
    } else {
        m_seekBar->setPosition(0.0);
        m_timeLabel->clear();
    }

    QString text;
    if (!m_message.isEmpty()) {
        text = m_message;
    } else {
        switch (state) {
            case PlayerCore::Opening:
                text = tr("Opening...");
                break;
            case PlayerCore::Playing:
                text = tr("Playing");
                break;
            case PlayerCore::Paused:
                text = tr("Paused");
                break;
            case PlayerCore::Stopped:
                text = tr("Stopped");
                break;
            default:
                break;
        }
        if (open) {
            const QString hw = m_core->hwDecoderName();
            if (!hw.isEmpty()) {
                text += QStringLiteral(" [%1]").arg(hw);
            }
            if (std::abs(m_core->speed() - 1.0) > 1e-6) {
                text += QStringLiteral(" (%1x)").arg(m_core->speed(), 0, 'f', 2);
            }
        }
    }
    if (m_stateLabel->text() != text) {
        m_stateLabel->setText(text);
    }

    if (m_settings.showStatistics) {
        const QString stats = open ? m_core->statistics() : QString();
        if (m_statsLabel->text() != stats) {
            m_statsLabel->setText(stats);
        }
    }

    if (m_subresyncDock->isVisible()) {
        // The panel is only useful with every line of the track in it.
        m_core->loadAllSubtitles();
        m_subresync->refresh();
    }
    if (open) {
        m_edl->setPosition(m_core->position());
    }

    for (const char* id : { "file.close", "file.saveImage", "file.saveImageAuto", "file.loadSubtitles", "file.properties",
                            "file.saveCopy", "file.saveThumbnails", "file.saveSubtitles", "navigate.goto", "favorites.add",
                            "file.downloadSubtitles", "edl.in", "edl.out", "edl.newClip", "edl.save" }) {
        command(QString::fromLatin1(id))->setEnabled(open);
    }
}

void MainWindow::updateTitle()
{
    if (m_currentUrl.isEmpty()) {
        setWindowTitle(QStringLiteral("MPC-HC"));
        setWindowFilePath(QString());
    } else {
        setWindowTitle(QStringLiteral("%1 - MPC-HC").arg(PlaylistWidget::displayName(m_currentUrl)));
    }
}

void MainWindow::showMessage(const QString& text)
{
    m_message = text;
    m_messageTimer.start(4000);
    updateUi();
}

void MainWindow::osd(const QString& text)
{
    if (m_core->isOpen() && m_core->hasVideo() && m_settings.showOsd) {
        m_video->showOsd(text);
    } else {
        showMessage(text);
    }
}

// ---------------------------------------------------------------------------
// Additional file commands
// ---------------------------------------------------------------------------

void MainWindow::openDisc()
{
    const QString directory = QFileDialog::getExistingDirectory(this, tr("Open DVD/BD"));
    if (directory.isEmpty()) {
        return;
    }
    QString error;
    const QString url = MediaUtils::resolveDisc(directory, &error);
    if (url.isEmpty()) {
        QMessageBox::warning(this, tr("Open DVD/BD"), error);
        return;
    }
    m_playlist->setItems({ url });
    playIndex(0);
}

void MainWindow::saveCopy()
{
    if (!m_core->isOpen() || isUrl(m_currentUrl) || !QFileInfo(m_currentUrl).isFile()) {
        showMessage(tr("Only local files can be copied"));
        return;
    }
    const QString target = QFileDialog::getSaveFileName(this, tr("Save a Copy"), m_currentUrl);
    if (target.isEmpty() || QFileInfo(target) == QFileInfo(m_currentUrl)) {
        return;
    }
    QFile::remove(target); // the dialog already asked about overwriting
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const bool ok = QFile::copy(m_currentUrl, target);
    QApplication::restoreOverrideCursor();
    showMessage(ok ? tr("Copy saved: %1").arg(QFileInfo(target).fileName()) : tr("Failed to save the copy"));
}

void MainWindow::saveThumbnails()
{
    if (!m_core->isOpen() || !m_core->hasVideo()) {
        return;
    }
    QSettings settings;
    const QString directory = settings.value("history/snapshotDirectory",
                                             QStandardPaths::writableLocation(QStandardPaths::PicturesLocation)).toString();
    const QString name = PlaylistWidget::displayName(m_currentUrl) + QStringLiteral("_thumbs.jpg");
    const QString path = QFileDialog::getSaveFileName(this, tr("Save Thumbnails"), QDir(directory).filePath(name),
                                                      tr("JPEG (*.jpg);;PNG (*.png)"));
    if (path.isEmpty()) {
        return;
    }
    settings.setValue("history/snapshotDirectory", QFileInfo(path).path());

    QApplication::setOverrideCursor(Qt::WaitCursor);
    QString error;
    const QImage sheet = MediaUtils::makeThumbnails(m_currentUrl, 4, 4, 1024, &error,
    [this](const QImage& frame, QSize cellSize) { return m_video->processImage(frame, cellSize); });
    QApplication::restoreOverrideCursor();
    if (sheet.isNull()) {
        QMessageBox::warning(this, tr("Save Thumbnails"), error);
    } else if (sheet.save(path, nullptr, 90)) {
        osd(tr("Thumbnails saved: %1").arg(QFileInfo(path).fileName()));
    } else {
        showMessage(tr("Failed to save the image"));
    }
}

void MainWindow::saveSubtitles()
{
    const int index = m_core->currentSubtitleTrack();
    if (index < 0) {
        return;
    }
    const int track = m_core->subtitleTracks()[index].subtitleTrack;
    if (!m_core->subtitles()->isTextTrack(track)) {
        showMessage(tr("Only text subtitles can be saved"));
        return;
    }
    QString base = isUrl(m_currentUrl) ? QStringLiteral("subtitles")
                   : QFileInfo(m_currentUrl).path() + QLatin1Char('/') + QFileInfo(m_currentUrl).completeBaseName();
    const QString path = QFileDialog::getSaveFileName(this, tr("Save Subtitles"), base + QStringLiteral(".srt"),
                                                      tr("SubRip (*.srt);;Advanced SubStation Alpha (*.ass)"));
    if (path.isEmpty()) {
        return;
    }
    showMessage(m_core->subtitles()->save(track, path) ? tr("Subtitles saved: %1").arg(QFileInfo(path).fileName())
                : tr("Failed to save the subtitles"));
}

void MainWindow::organizeFavorites()
{
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Organize Favorites"));
    auto* layout = new QHBoxLayout(&dialog);
    auto* list = new QListWidget(&dialog);
    for (const QString& entry : std::as_const(m_settings.favorites)) {
        const int separator = int(entry.indexOf(QLatin1Char(';')));
        const QString url = entry.mid(separator + 1);
        auto* item = new QListWidgetItem(QStringLiteral("%1 [%2]").arg(PlaylistWidget::displayName(url),
                                                                       SeekBar::formatTime(entry.left(separator).toDouble())), list);
        item->setData(Qt::UserRole, entry);
        item->setToolTip(url);
    }
    layout->addWidget(list, 1);

    auto* buttons = new QVBoxLayout;
    auto* up = new QPushButton(tr("Move Up"), &dialog);
    auto* down = new QPushButton(tr("Move Down"), &dialog);
    auto* remove = new QPushButton(tr("Delete"), &dialog);
    auto* ok = new QPushButton(tr("OK"), &dialog);
    auto* cancel = new QPushButton(tr("Cancel"), &dialog);
    ok->setDefault(true);
    for (QPushButton* button : { up, down, remove }) {
        buttons->addWidget(button);
    }
    buttons->addStretch(1);
    buttons->addWidget(ok);
    buttons->addWidget(cancel);
    layout->addLayout(buttons);

    const auto move = [list](int delta) {
        const int row = list->currentRow();
        const int target = row + delta;
        if (row < 0 || target < 0 || target >= list->count()) {
            return;
        }
        list->insertItem(target, list->takeItem(row));
        list->setCurrentRow(target);
    };
    connect(up, &QPushButton::clicked, &dialog, [move] { move(-1); });
    connect(down, &QPushButton::clicked, &dialog, [move] { move(1); });
    connect(remove, &QPushButton::clicked, &dialog, [list] { delete list->takeItem(list->currentRow()); });
    connect(ok, &QPushButton::clicked, &dialog, &QDialog::accept);
    connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
    dialog.resize(520, 320);

    if (dialog.exec() == QDialog::Accepted) {
        m_settings.favorites.clear();
        for (int i = 0; i < list->count(); i++) {
            m_settings.favorites << list->item(i)->data(Qt::UserRole).toString();
        }
    }
}

// ---------------------------------------------------------------------------
// Picture, sound and remote control
// ---------------------------------------------------------------------------

// Pushes the settings that live in the engine and the renderer.
void MainWindow::applyEngineSettings()
{
    m_core->setDeinterlace(m_settings.deinterlace);
    m_core->setAudioNormalize(m_settings.normalize);
    m_core->setAudioBoost(m_settings.boost / 100.0);
    m_core->setMultichannelAudio(m_settings.multichannel);
    m_video->setColorControls(m_settings.brightness, m_settings.contrast, m_settings.hue, m_settings.saturation);
    m_video->setLimitedOutput(m_settings.limitedOutput);
    applyEnhancement();
    m_core->setAudioFilters(m_settings.audioFilters);
    m_core->setChannelMapping(m_settings.channelMapping, m_settings.mappingLeft, m_settings.mappingRight);

    if (m_deinterlaceGroup) {
        m_deinterlaceGroup->actions().at(std::clamp(m_settings.deinterlace, 0, 2))->setChecked(true);
        m_resizerGroup->actions().at(std::clamp(m_settings.resizer, 0, 2))->setChecked(true);
        m_rangeGroup->actions().at(m_settings.limitedOutput ? 1 : 0)->setChecked(true);
        command(QStringLiteral("audio.normalize"))->setChecked(m_settings.normalize);
        command(QStringLiteral("audio.customMapping"))->setChecked(m_settings.channelMapping);
    }
    setupWebServer();
}

void MainWindow::openDevice()
{
    DeviceDialog dialog(this);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    const QString url = dialog.url();
    if (url.isEmpty()) {
        return;
    }
    m_playlist->setItems({ url });
    playIndex(0);
}

void MainWindow::downloadSubtitles()
{
    if (!m_core->isOpen()) {
        return;
    }
    const QString media = isUrl(m_currentUrl) ? m_currentUrl : toLocalPath(m_currentUrl);
    QStringList languages = Settings::splitLanguages(m_settings.subtitleLanguages);
    if (languages.isEmpty()) {
        languages << QLocale::system().name().left(2);
    }
    SubtitleDownloadDialog dialog(media, m_settings.subtitleApiKey, languages, this);
    if (dialog.exec() != QDialog::Accepted || dialog.downloadedFile().isEmpty()) {
        return;
    }
    if (m_core->loadSubtitleFile(dialog.downloadedFile())) {
        m_settings.subtitlesEnabled = true;
        osd(tr("Subtitles loaded"));
        m_video->update();
    } else {
        showMessage(tr("Failed to load subtitles"));
    }
}

// Hands the selected shaders to the renderer.
void MainWindow::applyShaders()
{
    const auto sources = [](const QStringList& names) {
        QList<VideoWidget::ShaderSource> result;
        for (const QString& name : names) {
            const QString code = Shaders::load(name);
            if (!code.isEmpty()) {
                result.append({ name, code });
            }
        }
        return result;
    };
    QList<VideoWidget::ShaderSource> postResize = sources(m_settings.shadersPost);
    if (m_settings.enhance && m_settings.enhanceSharpen > 0) {
        // The sharpening pass of the enhancement runs after everything else.
        static const char* const levels[] = { "0.4", "0.7", "1.0" };
        const QString code = Shaders::load(QStringLiteral("Sharpen (FSR RCAS)"));
        if (!code.isEmpty()) {
            postResize.append({ QStringLiteral("Enhancement"),
                                QStringLiteral("#define SHARPNESS %1\n").arg(QLatin1String(levels[std::clamp(m_settings.enhanceSharpen, 1, 3) - 1])) + code });
        }
    }
    m_video->setShaders(sources(m_settings.shadersPre), postResize);
    m_video->setShadersEnabled(m_settings.shadersPreEnabled, m_settings.shadersPostEnabled);
}

// Whether the frame interpolation of macOS takes care of smooth motion for
// the video that is open: it doubles the frame rate of 8 bit video up to
// 1080p. Everything else is left to the FFmpeg filters.
bool MainWindow::neuralInterpolation() const
{
    if (!m_settings.enhance || !m_settings.enhanceNeural || m_settings.enhanceMotion != 2
            || !m_core->isOpen() || !AppleFrameProcessor::isAvailable()) {
        return false;
    }
    const QSize size = m_core->codedVideoSize();
    const double rate = m_core->frameRate();
    return m_core->videoBitDepth() == 8 && rate > 1.0 && rate <= 31.0
           && AppleFrameProcessor::canInterpolate(size.width(), size.height());
}

// FFmpeg filters of the enhancement for the video that is open.
QString MainWindow::enhancementFilters() const
{
    QStringList filters;
    if (!m_settings.enhance) {
        return QString();
    }
    static const char* const denoise[] = { "hqdn3d=2:1.5:3:2.25", "hqdn3d=4:3:6:4.5", "hqdn3d=8:6:12:9" };
    if (m_settings.enhanceDenoise > 0) {
        filters << QString::fromLatin1(denoise[std::clamp(m_settings.enhanceDenoise, 1, 3) - 1]);
    }
    // Smooth motion: raise the frame rate to that of the screen (60 at most).
    const double sourceRate = m_core->isOpen() ? m_core->frameRate() : 0.0;
    const QScreen* display = screen();
    const double target = std::min(display ? display->refreshRate() : 60.0, 60.0);
    if (m_settings.enhanceMotion > 0 && sourceRate > 1.0 && target >= sourceRate * 1.3 && !neuralInterpolation()) {
        const QString rate = QString::number(target, 'f', 3);
        const QSize size = m_core->videoSize();
        // Motion estimation runs on the CPU and only keeps up with small
        // pictures; larger ones get the blended frames instead.
        if (m_settings.enhanceMotion == 2 && size.width() * size.height() <= 720 * 576) {
            filters << QStringLiteral("minterpolate=fps=%1:mi_mode=mci:mc_mode=obmc:me_mode=bilat:me=epzs:search_param=16").arg(rate);
        } else {
            filters << QStringLiteral("framerate=fps=%1").arg(rate);
        }
    }
    return filters.join(QLatin1Char(','));
}

// Applies the enhancement on top of the user's own resizer, filters and
// shaders (or removes it again).
void MainWindow::applyEnhancement()
{
    QStringList filters;
    for (const QString& chain : { enhancementFilters(), m_settings.videoFilters }) {
        if (!chain.isEmpty()) {
            filters << chain;
        }
    }
    m_core->setVideoFilters(filters.join(QLatin1Char(',')));
    const bool neural = m_settings.enhance && m_settings.enhanceNeural && AppleFrameProcessor::isAvailable();
    m_core->setAppleEnhancement(neural && m_settings.enhanceUpscale, neuralInterpolation());
    m_video->setResizer(m_settings.enhance && m_settings.enhanceUpscale ? 2 : m_settings.resizer);
    applyShaders();
}

void MainWindow::selectShaders()
{
    const Settings previous = m_settings;
    ShaderDialog dialog(m_settings, this);
    connect(&dialog, &ShaderDialog::changed, this, [this, &dialog] {
        dialog.store(m_settings);
        applyShaders();
    });
    connect(m_video, &VideoWidget::shadersCompiled, &dialog, &ShaderDialog::setLog);
    dialog.setLog(m_video->shaderLog());
    if (dialog.exec() == QDialog::Accepted) {
        dialog.store(m_settings);
        m_settings.save();
    } else {
        m_settings.shadersPre = previous.shadersPre;
        m_settings.shadersPost = previous.shadersPost;
        m_settings.shaderPresets = previous.shaderPresets;
        m_settings.shaderPreset = previous.shaderPreset;
    }
    applyShaders();
    updateShaderMenu();
}

void MainWindow::toggleShaders(bool postResize)
{
    bool& enabled = postResize ? m_settings.shadersPostEnabled : m_settings.shadersPreEnabled;
    enabled = !enabled;
    command(postResize ? QStringLiteral("shaders.togglePost") : QStringLiteral("shaders.togglePre"))->setChecked(enabled);
    m_video->setShadersEnabled(m_settings.shadersPreEnabled, m_settings.shadersPostEnabled);
    const QString name = postResize ? tr("Post-resize shaders") : tr("Pre-resize shaders");
    osd(QStringLiteral("%1: %2").arg(name, enabled ? tr("On") : tr("Off")));
}

void MainWindow::setShaderPreset(const QString& name)
{
    if (!m_settings.shaderPresets.contains(name)) {
        return;
    }
    const QVariantMap preset = m_settings.shaderPresets.value(name).toMap();
    m_settings.shadersPre = preset.value(QStringLiteral("pre")).toStringList();
    m_settings.shadersPost = preset.value(QStringLiteral("post")).toStringList();
    m_settings.shaderPreset = name;
    applyShaders();
    updateShaderMenu();
    osd(tr("Shader preset: %1").arg(name));
}

void MainWindow::stepShaderPreset(int delta)
{
    const QStringList names = m_settings.shaderPresets.keys();
    if (names.isEmpty()) {
        return;
    }
    int index = int(names.indexOf(m_settings.shaderPreset));
    const int count = int(names.size());
    index = index < 0 ? (delta > 0 ? 0 : count - 1) : (index + delta + count) % count;
    setShaderPreset(names.at(index));
}

void MainWindow::updateShaderMenu()
{
    m_shaderMenu->clear();
    m_shaderMenu->addAction(command(QStringLiteral("shaders.select")));
    m_shaderMenu->addSeparator();
    m_shaderMenu->addAction(command(QStringLiteral("shaders.togglePre")));
    m_shaderMenu->addAction(command(QStringLiteral("shaders.togglePost")));
    if (m_settings.shaderPresets.isEmpty()) {
        return;
    }
    m_shaderMenu->addSeparator();
    const QStringList names = m_settings.shaderPresets.keys();
    for (const QString& name : names) {
        QAction* action = m_shaderMenu->addAction(name);
        connect(action, &QAction::triggered, this, [this, name] { setShaderPreset(name); });
        action->setCheckable(true);
        action->setChecked(name == m_settings.shaderPreset);
    }
}

void MainWindow::changeColor(int control, int delta)
{
    int* values[] = { &m_settings.brightness, &m_settings.contrast, &m_settings.hue, &m_settings.saturation };
    const QString names[] = { tr("Brightness"), tr("Contrast"), tr("Hue"), tr("Saturation") };
    if (control < 0) {
        for (int* value : values) {
            *value = 0;
        }
        osd(tr("Color settings restored"));
    } else {
        const int limit = control == 2 ? 180 : 100;
        *values[control] = std::clamp(*values[control] + delta * (control == 2 ? 5 : 2), -limit, limit);
        osd(QStringLiteral("%1: %2").arg(names[control]).arg(*values[control]));
    }
    m_video->setColorControls(m_settings.brightness, m_settings.contrast, m_settings.hue, m_settings.saturation);
}

void MainWindow::changeBoost(int delta)
{
    m_settings.boost = std::clamp(m_settings.boost + delta, 100, 300);
    m_core->setAudioBoost(m_settings.boost / 100.0);
    osd(tr("Volume boost: %1%").arg(m_settings.boost));
}

void MainWindow::updateInfoPanel()
{
    QStringList lines;
    if (m_core->isOpen()) {
        const QMap<QString, QString> tags = m_core->metadata();
        const auto add = [&](const QString& label, const QStringList& keys) {
            for (const QString& key : keys) {
                const QString value = tags.value(key).simplified();
                if (!value.isEmpty()) {
                    lines << QStringLiteral("%1: %2").arg(label, value);
                    return;
                }
            }
        };
        add(tr("Title"), { QStringLiteral("title") });
        add(tr("Author"), { QStringLiteral("artist"), QStringLiteral("author"), QStringLiteral("album_artist") });
        add(tr("Album"), { QStringLiteral("album") });
        add(tr("Date"), { QStringLiteral("date"), QStringLiteral("creation_time"), QStringLiteral("year") });
        add(tr("Copyright"), { QStringLiteral("copyright") });
        add(tr("Description"), { QStringLiteral("description"), QStringLiteral("comment") });
    }
    if (lines.isEmpty()) {
        lines << tr("Title") + QStringLiteral(": ") + (m_currentUrl.isEmpty() ? QString() : PlaylistWidget::displayName(m_currentUrl));
    }
    const int before = m_infoLabel->sizeHint().height();
    m_infoLabel->setText(lines.join(QLatin1Char('\n')));
    if (m_infoLabel->sizeHint().height() != before) {
        QTimer::singleShot(0, this, [this] { m_pane->relayout(); });
    }
}

void MainWindow::setupWebServer()
{
    if (!m_settings.webEnabled) {
        if (m_web) {
            m_web->stop();
        }
        return;
    }
    if (!m_web) {
        m_web = new WebServer(this);
        m_web->statusProvider = [this] {
            WebServer::Status status;
            status.version = QApplication::applicationVersion();
            status.volume = m_settings.volume;
            status.muted = m_settings.muted;
            if (m_core->isOpen()) {
                status.file = PlaylistWidget::displayName(m_currentUrl);
                status.filePath = m_currentUrl;
                status.positionMs = qint64(m_core->position() * 1000.0);
                status.durationMs = qint64(m_core->duration() * 1000.0);
                status.rate = m_core->speed();
                status.state = m_core->state() == PlayerCore::Playing ? 2 : m_core->state() == PlayerCore::Paused ? 1 : 0;
                status.stateText = status.state == 2 ? QStringLiteral("Playing") : status.state == 1 ? QStringLiteral("Paused")
                                   : QStringLiteral("Stopped");
            } else {
                status.stateText = QStringLiteral("N/A");
            }
            return status;
        };
        m_web->commandHandler = [this](int id, const QUrlQuery & query) { return webCommand(id, query); };
        m_web->snapshotProvider = [this] {
            QByteArray data;
            const QImage image = m_video->currentImage();
            if (!image.isNull()) {
                QBuffer buffer(&data);
                buffer.open(QIODevice::WriteOnly);
                image.scaledToWidth(std::min(image.width(), 960), Qt::SmoothTransformation).save(&buffer, "JPG", 85);
            }
            return data;
        };
    }
    if (m_web->isRunning() && m_web->port() == m_settings.webPort
            && m_web->property("localOnly").toBool() == m_settings.webLocalOnly) {
        return;
    }
    m_web->setProperty("localOnly", m_settings.webLocalOnly);
    if (!m_web->start(quint16(m_settings.webPort), m_settings.webLocalOnly)) {
        showMessage(tr("Web interface: port %1 is not available").arg(m_settings.webPort));
    }
}

// Commands use the numbers of the Windows version so that existing remote
// control apps keep working.
bool MainWindow::webCommand(int id, const QUrlQuery& query)
{
    if (id == -1) { // seek
        if (!m_core->isOpen()) {
            return false;
        }
        double seconds = 0.0;
        if (query.hasQueryItem(QStringLiteral("percent"))) {
            m_core->seek(m_core->duration() * query.queryItemValue(QStringLiteral("percent")).toDouble() / 100.0);
        } else if (parseTime(query.queryItemValue(QStringLiteral("position"), QUrl::FullyDecoded), seconds)) {
            m_core->seek(seconds);
        } else {
            return false;
        }
        return true;
    }
    if (id == -2) { // volume
        setVolume(query.queryItemValue(QStringLiteral("volume")).toInt(), false);
        return true;
    }
    static const QHash<int, QString> commands = {
        { 804, "file.close" }, { 807, "file.saveImageAuto" }, { 816, "file.exit" }, { 824, "view.playlist" },
        { 830, "view.fullscreen" }, { 887, "play.play" }, { 888, "play.pause" }, { 889, "play.playPause" },
        { 890, "play.stop" }, { 891, "play.frameStep" }, { 892, "play.frameStepBack" }, { 894, "play.decRate" },
        { 895, "play.incRate" }, { 896, "play.resetRate" }, { 899, "play.seekBackwardSmall" },
        { 900, "play.seekForwardSmall" }, { 901, "play.seekBackwardMedium" }, { 902, "play.seekForwardMedium" },
        { 903, "play.seekBackwardLarge" }, { 904, "play.seekForwardLarge" }, { 907, "volume.up" },
        { 908, "volume.down" }, { 909, "volume.mute" }, { 919, "navigate.previousFile" },
        { 920, "navigate.nextFile" }, { 921, "navigate.previous" }, { 922, "navigate.next" },
        { 952, "stream.audioNext" }, { 954, "stream.subNext" }, { 956, "stream.subOnOff" }, { 996, "play.seekStart" }
    };
    QAction* action = command(commands.value(id));
    if (!action) {
        return false;
    }
    // Run after the HTTP response has been written.
    QTimer::singleShot(0, action, &QAction::trigger);
    return true;
}

// ---------------------------------------------------------------------------
// Events
// ---------------------------------------------------------------------------

void MainWindow::closeEvent(QCloseEvent* event)
{
    rememberPosition();
    if (m_web) {
        m_web->stop();
    }
    if (isFullScreen()) {
        m_playlistDock->setVisible(m_playlistWasVisible);
        m_settings.showPlaylist = m_playlistWasVisible;
    } else {
        QSettings settings;
        settings.setValue("window/geometry", saveGeometry());
        settings.setValue("window/state", saveState());
    }
    m_settings.save();
    m_core->close();
    event->accept();
}

void MainWindow::dragEnterEvent(QDragEnterEvent* event)
{
    if (event->mimeData()->hasUrls()) {
        event->acceptProposedAction();
    }
}

void MainWindow::dropEvent(QDropEvent* event)
{
    QStringList paths;
    for (const QUrl& url : event->mimeData()->urls()) {
        paths << (url.isLocalFile() ? url.toLocalFile() : url.toString());
    }
    if (!paths.isEmpty()) {
        event->acceptProposedAction();
        openFiles(paths, event->modifiers() & Qt::ShiftModifier);
    }
}

void MainWindow::contextMenuEvent(QContextMenuEvent* event)
{
    // The whole main menu as a popup, like in the original player.
    QMenu menu(this);
    menu.addAction(command(QStringLiteral("play.playPause")));
    menu.addAction(command(QStringLiteral("play.stop")));
    menu.addSeparator();
    menu.addAction(command(QStringLiteral("view.fullscreen")));
    menu.addSeparator();
    for (QMenu* submenu : { m_fileMenu, m_viewMenu, m_playMenu, m_navigateMenu, m_favoritesMenu, m_helpMenu }) {
        menu.addMenu(submenu);
    }
    menu.exec(event->globalPos());
}

void MainWindow::changeEvent(QEvent* event)
{
    if ((event->type() == QEvent::PaletteChange || event->type() == QEvent::ThemeChange) && m_muteButton && !m_commands.isEmpty()) {
        updateIcons();
    }
    QMainWindow::changeEvent(event);
}
