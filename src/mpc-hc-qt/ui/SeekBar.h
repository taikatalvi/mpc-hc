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

#include <QList>
#include <QWidget>

// Seek bar in the style of the original player: a flat channel with a small
// thumb, chapter marks and a time tooltip under the mouse.
class SeekBar : public QWidget
{
    Q_OBJECT

public:
    explicit SeekBar(QWidget* parent = nullptr);

    void setDuration(double seconds);
    void setPosition(double seconds);
    void setChapters(const QList<double>& chapters);
    void setSeekable(bool seekable);
    bool isDragging() const { return m_dragging; }

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

    static QString formatTime(double seconds, bool withMilliseconds = false);

signals:
    // Emitted while dragging and on click; "finished" marks the final value.
    void seekRequested(double seconds, bool finished);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    QRect channelRect() const;
    double positionAt(int x) const;

    double m_duration = 0.0;
    double m_position = 0.0;
    QList<double> m_chapters;
    bool m_seekable = false;
    bool m_dragging = false;
};
