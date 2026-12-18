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

class QComboBox;
class QListWidget;
class QPlainTextEdit;

// The pixel shaders the player knows about: the ones built into the
// executable and the "*.glsl" files in the user's shader folder (a user file
// replaces the built-in shader with the same name).
namespace Shaders
{
    QString userDirectory();
    QStringList available();
    // Source code of a shader, empty if it does not exist.
    QString load(const QString& name);
}

// "Select Shaders": the lists of active pre-resize and post-resize shaders
// and the presets. Every change is applied at once so that it can be judged
// on the playing video.
class ShaderDialog : public QDialog
{
    Q_OBJECT

public:
    ShaderDialog(const Settings& settings, QWidget* parent = nullptr);

    // Copies the edited lists and presets into the settings.
    void store(Settings& settings) const;
    // Shows the output of the shader compiler.
    void setLog(const QString& log);

signals:
    void changed();

private:
    QWidget* createActiveList(const QString& title, QListWidget*& list);
    void fillAvailable();
    void setLists(const QStringList& preResize, const QStringList& postResize);
    QStringList names(const QListWidget* list) const;
    void savePreset();
    void deletePreset();
    void loadPreset(const QString& name);

    QListWidget* m_available = nullptr;
    QListWidget* m_preResize = nullptr;
    QListWidget* m_postResize = nullptr;
    QComboBox* m_presets = nullptr;
    QPlainTextEdit* m_log = nullptr;
    QVariantMap m_presetMap;
};
