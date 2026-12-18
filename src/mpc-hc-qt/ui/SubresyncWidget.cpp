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

#include "SubresyncWidget.h"

#include "SeekBar.h"

#include <QApplication>
#include <QCheckBox>
#include <QHeaderView>
#include <QLineEdit>
#include <QTableWidget>
#include <QVBoxLayout>

#include <cmath>

namespace
{
    constexpr int kIdRole = Qt::UserRole;
    constexpr int kStartRole = Qt::UserRole + 1;
    constexpr int kDurationRole = Qt::UserRole + 2;

    bool parseTime(const QString& text, double& seconds)
    {
        const QStringList parts = text.trimmed().split(QLatin1Char(':'));
        if (parts.isEmpty() || parts.size() > 3) {
            return false;
        }
        double value = 0.0;
        for (const QString& part : parts) {
            bool ok = false;
            const double number = QString(part).replace(QLatin1Char(','), QLatin1Char('.')).toDouble(&ok);
            if (!ok || number < 0.0) {
                return false;
            }
            value = value * 60.0 + number;
        }
        seconds = value;
        return true;
    }
}

SubresyncWidget::SubresyncWidget(PlayerCore* core, QWidget* parent)
    : QWidget(parent)
    , m_core(core)
    , m_table(new QTableWidget(0, 3, this))
    , m_shiftFollowing(new QCheckBox(tr("Move the following lines too"), this))
{
    m_table->setHorizontalHeaderLabels({ tr("Time"), tr("End"), tr("Text") });
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    m_table->verticalHeader()->hide();
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setAlternatingRowColors(true);
    m_table->setFocusPolicy(Qt::ClickFocus);
    m_shiftFollowing->setChecked(true);
    m_shiftFollowing->setFocusPolicy(Qt::NoFocus);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(2);
    layout->addWidget(m_table);
    layout->addWidget(m_shiftFollowing);

    connect(m_table, &QTableWidget::cellChanged, this, &SubresyncWidget::onItemChanged);
    connect(m_table, &QTableWidget::cellDoubleClicked, this, [this](int row, int column) {
        if (column != 2) {
            return; // the time cells are edited on double click
        }
        if (const QTableWidgetItem* item = m_table->item(row, 0)) {
            emit seekRequested(item->data(kStartRole).toLongLong() / 1000.0 - m_core->subtitleTimeOffset());
        }
    });
}

void SubresyncWidget::refresh()
{
    int track = -1;
    const int index = m_core->currentSubtitleTrack();
    if (index >= 0 && index < m_core->subtitleTracks().size()) {
        track = m_core->subtitleTracks()[index].subtitleTrack;
    }
    const quint64 revision = m_core->subtitles()->revision();
    if (track == m_track && revision == m_revision) {
        return;
    }
    const QWidget* focus = QApplication::focusWidget();
    if (qobject_cast<const QLineEdit*>(focus) && m_table->isAncestorOf(focus)) {
        return; // do not pull the table from under the cell editor
    }
    m_track = track;
    m_revision = revision;
    rebuild();
}

void SubresyncWidget::rebuild()
{
    m_updating = true;
    const int currentRow = m_table->currentRow();
    const QVector<Subtitles::EventInfo> events = m_track >= 0 ? m_core->subtitles()->events(m_track)
                                                 : QVector<Subtitles::EventInfo>();
    const qint64 offset = qint64(std::llround(m_core->subtitleTimeOffset() * 1000.0));
    m_table->setRowCount(int(events.size()));
    for (int row = 0; row < events.size(); row++) {
        const Subtitles::EventInfo& event = events[row];
        auto* start = new QTableWidgetItem(SeekBar::formatTime((event.start - offset) / 1000.0, true));
        start->setData(kIdRole, event.id);
        start->setData(kStartRole, event.start);
        start->setData(kDurationRole, event.duration);
        auto* end = new QTableWidgetItem(SeekBar::formatTime((event.start + event.duration - offset) / 1000.0, true));
        auto* text = new QTableWidgetItem(QString(event.text).replace(QLatin1Char('\n'), QStringLiteral(" | ")));
        text->setFlags(text->flags() & ~Qt::ItemIsEditable);
        m_table->setItem(row, 0, start);
        m_table->setItem(row, 1, end);
        m_table->setItem(row, 2, text);
    }
    if (currentRow >= 0 && currentRow < m_table->rowCount()) {
        m_table->setCurrentCell(currentRow, 0);
    }
    m_updating = false;
}

void SubresyncWidget::onItemChanged(int row, int column)
{
    if (m_updating || column > 1 || m_track < 0) {
        return;
    }
    const QTableWidgetItem* first = m_table->item(row, 0);
    const QTableWidgetItem* edited = m_table->item(row, column);
    if (!first || !edited) {
        return;
    }
    const int id = first->data(kIdRole).toInt();
    qint64 start = first->data(kStartRole).toLongLong();
    qint64 duration = first->data(kDurationRole).toLongLong();
    const qint64 offset = qint64(std::llround(m_core->subtitleTimeOffset() * 1000.0));

    double seconds = 0.0;
    if (parseTime(edited->text(), seconds)) {
        const qint64 value = qint64(std::llround(seconds * 1000.0)) + offset;
        if (column == 0) {
            m_core->subtitles()->setEventTiming(m_track, id, value, duration, m_shiftFollowing->isChecked());
        } else if (value > start) {
            m_core->subtitles()->setEventTiming(m_track, id, start, value - start, false);
        }
        emit timingChanged();
    }
    // Show the normalized (or restored) values.
    m_revision = m_core->subtitles()->revision();
    rebuild();
}
