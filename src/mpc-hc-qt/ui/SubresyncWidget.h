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

#include <QWidget>

class QCheckBox;
class QTableWidget;

// Subtitle resynchronization panel: lists the lines of the selected text
// subtitle track and lets the user retime them. Double-clicking a line jumps
// to it; the result can be written with File > Subtitles > Save Subtitles.
class SubresyncWidget : public QWidget
{
    Q_OBJECT

public:
    explicit SubresyncWidget(PlayerCore* core, QWidget* parent = nullptr);

    // Reloads the table if the track or its events changed.
    void refresh();

signals:
    void seekRequested(double position);
    void timingChanged();

private:
    void rebuild();
    void onItemChanged(int row, int column);

    PlayerCore* m_core;
    QTableWidget* m_table;
    QCheckBox* m_shiftFollowing;
    int m_track = -2;
    quint64 m_revision = 0;
    bool m_updating = false;
};
