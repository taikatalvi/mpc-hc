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

#include "SeekBar.h"

#include <QMouseEvent>
#include <QPainter>
#include <QToolTip>

#include <algorithm>
#include <cmath>

SeekBar::SeekBar(QWidget* parent)
    : QWidget(parent)
{
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setFocusPolicy(Qt::NoFocus);
}

QString SeekBar::formatTime(double seconds, bool withMilliseconds)
{
    if (seconds < 0.0 || std::isnan(seconds)) {
        seconds = 0.0;
    }
    const qint64 ms = qint64(seconds * 1000.0 + 0.5);
    const qint64 total = ms / 1000;
    QString text = QStringLiteral("%1:%2:%3")
                   .arg(total / 3600, 2, 10, QLatin1Char('0'))
                   .arg((total / 60) % 60, 2, 10, QLatin1Char('0'))
                   .arg(total % 60, 2, 10, QLatin1Char('0'));
    if (withMilliseconds) {
        text += QStringLiteral(".%1").arg(ms % 1000, 3, 10, QLatin1Char('0'));
    }
    return text;
}

void SeekBar::setDuration(double seconds)
{
    m_duration = std::max(seconds, 0.0);
    update();
}

void SeekBar::setPosition(double seconds)
{
    if (m_dragging) {
        return;
    }
    seconds = std::clamp(seconds, 0.0, std::max(m_duration, 0.0));
    if (seconds != m_position) {
        m_position = seconds;
        update();
    }
}

void SeekBar::setChapters(const QList<double>& chapters)
{
    m_chapters = chapters;
    update();
}

void SeekBar::setSeekable(bool seekable)
{
    m_seekable = seekable;
    if (!seekable) {
        m_dragging = false;
    }
    update();
}

QSize SeekBar::sizeHint() const
{
    return QSize(200, 20);
}

QSize SeekBar::minimumSizeHint() const
{
    return QSize(60, 20);
}

QRect SeekBar::channelRect() const
{
    return QRect(8, height() / 2 - 3, width() - 16, 7);
}

double SeekBar::positionAt(int x) const
{
    const QRect channel = channelRect();
    if (channel.width() <= 0 || m_duration <= 0.0) {
        return 0.0;
    }
    const double fraction = std::clamp(double(x - channel.left()) / channel.width(), 0.0, 1.0);
    return fraction * m_duration;
}

void SeekBar::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    const QPalette pal = palette();
    const QRect channel = channelRect();
    const bool enabled = m_seekable && m_duration > 0.0;

    // Sunken channel
    painter.setPen(pal.color(QPalette::Mid));
    painter.setBrush(enabled ? pal.color(QPalette::Base) : pal.color(QPalette::Window));
    painter.drawRect(channel.adjusted(0, 0, -1, -1));

    if (!enabled) {
        return;
    }

    const double fraction = std::clamp(m_position / m_duration, 0.0, 1.0);
    const int x = channel.left() + int(std::lround(fraction * (channel.width() - 1)));

    // Elapsed part
    painter.fillRect(QRect(channel.left() + 1, channel.top() + 1, std::max(0, x - channel.left() - 1), channel.height() - 2),
                     pal.color(QPalette::Highlight));

    // Chapter marks
    painter.setPen(pal.color(QPalette::Text));
    for (const double chapter : m_chapters) {
        if (chapter <= 0.0 || chapter >= m_duration) {
            continue;
        }
        const int cx = channel.left() + int(std::lround(chapter / m_duration * (channel.width() - 1)));
        painter.drawLine(cx, channel.top() + 1, cx, channel.bottom() - 1);
    }

    // Thumb
    const QRect thumb(x - 4, channel.top() - 5, 9, channel.height() + 10);
    painter.setPen(pal.color(QPalette::Shadow));
    painter.setBrush(pal.color(QPalette::Button));
    painter.drawRect(thumb.adjusted(0, 0, -1, -1));
    painter.setPen(pal.color(QPalette::Light));
    painter.drawLine(thumb.left() + 1, thumb.top() + 1, thumb.right() - 2, thumb.top() + 1);
    painter.drawLine(thumb.left() + 1, thumb.top() + 1, thumb.left() + 1, thumb.bottom() - 2);
}

void SeekBar::mousePressEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton && m_seekable && m_duration > 0.0) {
        m_dragging = true;
        m_position = positionAt(event->pos().x());
        update();
        emit seekRequested(m_position, false);
    }
}

void SeekBar::mouseMoveEvent(QMouseEvent* event)
{
    if (m_duration > 0.0 && m_seekable) {
        const double position = positionAt(event->pos().x());
        QToolTip::showText(event->globalPosition().toPoint() - QPoint(24, 38), formatTime(position), this);
        if (m_dragging) {
            m_position = position;
            update();
            emit seekRequested(m_position, false);
        }
    }
}

void SeekBar::mouseReleaseEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton && m_dragging) {
        m_position = positionAt(event->pos().x());
        m_dragging = false;
        update();
        emit seekRequested(m_position, true);
    }
}

void SeekBar::leaveEvent(QEvent*)
{
    QToolTip::hideText();
}
