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

#include <QWidget>

class QTableWidget;

// Edit List Editor: marks clips (in / out points) of the playing file and
// stores them in "<file>.edl", one clip per line with tab separated fields
// "in, out, name" - the format written by the Windows version.
class EdlWidget : public QWidget
{
    Q_OBJECT

public:
    explicit EdlWidget(QWidget* parent = nullptr);

    // Loads the edit list that belongs to a media file (empty: none).
    void setMediaFile(const QString& path);
    void setPosition(double seconds) { m_position = seconds; }

    void setIn();
    void setOut();
    void newClip();
    bool save();

    static QString formatTime(double seconds);
    // Returns a negative value for text that is not a time.
    static double parseTime(const QString& text);

signals:
    void seekRequested(double seconds);
    void message(const QString& text);

private:
    int currentOrNewRow();
    void setCell(int row, int column, const QString& text);

    QTableWidget* m_table = nullptr;
    QString m_fileName;
    double m_position = 0.0;
};
