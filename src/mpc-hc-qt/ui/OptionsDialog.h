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

#include "Settings.h"

#include <QDialog>
#include <QKeySequence>
#include <QList>

class QCheckBox;
class QComboBox;
class QFontComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSlider;
class QSpinBox;
class QTableWidget;

struct ShortcutEntry {
    QString id;
    QString text;
    QKeySequence current;
    QKeySequence defaultKey;
};

class OptionsDialog : public QDialog
{
    Q_OBJECT

public:
    OptionsDialog(const Settings& settings, const QList<ShortcutEntry>& shortcuts, QWidget* parent = nullptr);

    // Settings with the values edited in the dialog applied.
    Settings settings() const;
    QList<ShortcutEntry> shortcuts() const;

private:
    QWidget* createPlayerPage();
    QWidget* createPlaybackPage();
    QWidget* createAudioPage();
    QWidget* createVideoPage();
    QWidget* createWebPage();
    QWidget* createSubtitlesPage();
    QWidget* createKeysPage();
    QLineEdit* createFilterEdit(const QString& chain, bool video, QLabel*& status);

    Settings m_settings;
    QList<ShortcutEntry> m_shortcuts;

    QCheckBox* m_rememberPosition = nullptr;
    QCheckBox* m_keepHistory = nullptr;
    QCheckBox* m_showOsd = nullptr;
    QCheckBox* m_launchFullscreen = nullptr;
    QComboBox* m_autoZoom = nullptr;
    QComboBox* m_language = nullptr;

    QCheckBox* m_multichannel = nullptr;
    QCheckBox* m_normalize = nullptr;
    QSpinBox* m_boost = nullptr;

    QComboBox* m_deinterlace = nullptr;
    QComboBox* m_resizer = nullptr;
    QLineEdit* m_videoFilters = nullptr;
    QLineEdit* m_audioFilters = nullptr;
    QCheckBox* m_channelMapping = nullptr;
    QCheckBox* m_mapping[2][8] = {};
    QLineEdit* m_subtitleApiKey = nullptr;
    QComboBox* m_outputRange = nullptr;
    QSlider* m_brightness = nullptr;
    QSlider* m_contrast = nullptr;
    QSlider* m_hue = nullptr;
    QSlider* m_saturation = nullptr;

    QCheckBox* m_customStyle = nullptr;
    QFontComboBox* m_subtitleFont = nullptr;
    QSpinBox* m_subtitleFontSize = nullptr;
    QCheckBox* m_subtitleBold = nullptr;
    QPushButton* m_subtitleColor = nullptr;
    QPushButton* m_subtitleOutlineColor = nullptr;
    QSpinBox* m_subtitleOutline = nullptr;
    QSpinBox* m_subtitleShadow = nullptr;

    QCheckBox* m_webEnabled = nullptr;
    QSpinBox* m_webPort = nullptr;
    QCheckBox* m_webLocalOnly = nullptr;

    QCheckBox* m_hwDecoding = nullptr;
    QLineEdit* m_audioLanguages = nullptr;
    QSpinBox* m_volumeStep = nullptr;
    QSpinBox* m_seekSmall = nullptr;
    QSpinBox* m_seekMedium = nullptr;
    QSpinBox* m_seekLarge = nullptr;
    QSpinBox* m_speedStep = nullptr;

    QCheckBox* m_autoloadSubtitles = nullptr;
    QLineEdit* m_subtitleLanguages = nullptr;
    QComboBox* m_subtitleEncoding = nullptr;
    QSpinBox* m_subtitleScale = nullptr;
    QSpinBox* m_subtitlePosition = nullptr;

    QTableWidget* m_keys = nullptr;
};
