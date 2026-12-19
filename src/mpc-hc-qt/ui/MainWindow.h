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
#include "../platform/SleepInhibitor.h"
#include "OptionsDialog.h"
#include "Settings.h"

#include <QElapsedTimer>
#include <QMainWindow>
#include <QPoint>
#include <QTimer>

#include <functional>

class PlayerPane;
class PlaylistWidget;
class SeekBar;
class SubresyncWidget;
class EdlWidget;
class WebServer;
class QUrlQuery;
class VideoWidget;
class QActionGroup;
class QDockWidget;
class QLabel;
class QMenu;
class QSlider;
class QToolButton;

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    struct StartOptions {
        double startPosition = 0.0; // seconds
        bool fullscreen = false;
        bool closeAfterPlayback = false;
        int volume = -1;
        bool mute = false;
    };

    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

    void setStartOptions(const StartOptions& options);
    void setCommandLineHelp(const QString& text) { m_commandLineHelp = text; }

    // Replaces (or extends) the playlist with the given files, directories
    // and URLs and starts playing the first new entry.
    void openFiles(const QStringList& paths, bool append = false);

protected:
    void closeEvent(QCloseEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;
    void changeEvent(QEvent* event) override;

private:
    struct Command {
        QString id;
        QAction* action = nullptr;
        QKeySequence defaultKey;
    };

    // Construction
    void createActions();
    void createMenus();
    void createControls();
    void updateIcons();
    QAction* addCommand(const QString& id, const QString& text, const QKeySequence& key,
                        const std::function<void()>& handler, bool checkable = false);
    QAction* command(const QString& id) const;

    // File handling
    void playIndex(int index, double startPosition = -1.0);
    void openUrl(const QString& url, double startPosition);
    void closeMedia();
    void quickOpen();
    void openFileOrUrl();
    void openDirectory();
    void loadSubtitles();
    void saveSubtitles();
    void openDisc();
    void saveCopy();
    void saveThumbnails();
    void saveImage(bool automatic);
    void showProperties();
    void playAdjacentFile(int direction);
    void rememberPosition();
    QStringList expandPaths(const QStringList& paths) const;

    // Playback
    void onMediaOpened();
    void onOpenFailed(const QString& message);
    void onEndOfFile();
    void onStateChanged(PlayerCore::State state);
    void seekBy(int milliseconds, bool accurate);
    void navigate(int direction);
    void navigateFile(int direction);
    void goTo();
    void changeSpeed(int direction);
    void setVolume(int volume, bool showOsd = true);
    void setMuted(bool muted);
    void changeAudioDelay(int milliseconds);
    void changeSubtitleDelay(int milliseconds);
    void cycleAudioTrack(int direction);
    void cycleSubtitleTrack(int direction);
    void toggleSubtitles();
    void changeColor(int control, int delta);
    void changeBoost(int delta);
    void applyEngineSettings();
    void applyShaders();
    void applyEnhancement();
    QString enhancementFilters() const;
    bool neuralInterpolation() const;
    void openDevice();
    void downloadSubtitles();
    void selectShaders();
    void toggleShaders(bool postResize);
    void stepShaderPreset(int delta);
    void setShaderPreset(const QString& name);
    void updateShaderMenu();
    void setupWebServer();
    bool webCommand(int command, const QUrlQuery& query);
    void organizeFavorites();
    void updateInfoPanel();

    // View
    void toggleFullscreen();
    void zoom(double factor);
    void zoomAutoFit();
    void applyAutoZoom();
    void applyPanelVisibility();
    void setViewPreset(int preset);
    void setAlwaysOnTop(bool onTop);
    void showOptions();
    void showAbout();
    void fullscreenTick();

    // Dynamic menus
    void fillRecentMenu();
    void fillAudioMenu();
    void fillSubtitleMenu();
    void fillChapterMenu();
    void fillFavoritesMenu();

    void updateUi();
    void updateTitle();
    void showMessage(const QString& text);
    void osd(const QString& text);

    Settings m_settings;
    StartOptions m_startOptions;
    QString m_commandLineHelp;

    PlayerCore* m_core;
    PlayerPane* m_pane;
    VideoWidget* m_video;
    SeekBar* m_seekBar;
    QWidget* m_controls;
    QLabel* m_statsLabel;
    QLabel* m_infoLabel;
    QWidget* m_statusRow;
    QLabel* m_stateLabel;
    QLabel* m_timeLabel;
    QSlider* m_volumeSlider;
    QToolButton* m_playButton = nullptr;
    QToolButton* m_pauseButton = nullptr;
    QToolButton* m_stopButton = nullptr;
    QToolButton* m_muteButton = nullptr;
    QList<QPair<QToolButton*, int>> m_iconButtons;
    PlaylistWidget* m_playlist;
    QDockWidget* m_playlistDock;
    SubresyncWidget* m_subresync;
    QDockWidget* m_subresyncDock;
    EdlWidget* m_edl = nullptr;
    QDockWidget* m_edlDock = nullptr;
    WebServer* m_web = nullptr;

    QList<Command> m_commands;
    QMenu* m_fileMenu = nullptr;
    QMenu* m_viewMenu = nullptr;
    QMenu* m_playMenu = nullptr;
    QMenu* m_navigateMenu = nullptr;
    QMenu* m_favoritesMenu = nullptr;
    QMenu* m_helpMenu = nullptr;
    QMenu* m_recentMenu = nullptr;
    QMenu* m_audioMenu = nullptr;
    QMenu* m_subtitleMenu = nullptr;
    QMenu* m_chapterMenu = nullptr;
    QActionGroup* m_frameModeGroup = nullptr;
    QActionGroup* m_aspectGroup = nullptr;
    QActionGroup* m_repeatGroup = nullptr;
    QActionGroup* m_afterPlaybackGroup = nullptr;
    QActionGroup* m_deinterlaceGroup = nullptr;
    QActionGroup* m_resizerGroup = nullptr;
    QMenu* m_shaderMenu = nullptr;
    QActionGroup* m_sharpenGroup = nullptr;
    QActionGroup* m_denoiseGroup = nullptr;
    QActionGroup* m_motionGroup = nullptr;
    QActionGroup* m_rangeGroup = nullptr;

    QTimer m_uiTimer;
    QTimer m_fullscreenTimer;
    QTimer m_messageTimer;
    QString m_message;
    QPoint m_lastCursorPos;
    QElapsedTimer m_cursorIdle;
    bool m_playlistWasVisible = false;
    bool m_pendingFullscreen = false;
    QString m_currentUrl;
    SleepInhibitor m_sleepInhibitor;
};
