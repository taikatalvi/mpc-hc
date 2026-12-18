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

#include "EdlWidget.h"

#include <QFile>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QPushButton>
#include <QRegularExpression>
#include <QTableWidget>
#include <QTextStream>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <functional>

EdlWidget::EdlWidget(QWidget* parent)
    : QWidget(parent)
{
    m_table = new QTableWidget(0, 3, this);
    m_table->setHorizontalHeaderLabels({ tr("In"), tr("Out"), tr("Name") });
    m_table->horizontalHeader()->setStretchLastSection(true);
    m_table->verticalHeader()->setDefaultSectionSize(22);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);

    auto* buttons = new QHBoxLayout;
    const auto addButton = [this, buttons](const QString& text, const std::function<void()>& handler) {
        auto* button = new QPushButton(text, this);
        button->setFocusPolicy(Qt::NoFocus);
        buttons->addWidget(button);
        connect(button, &QPushButton::clicked, this, handler);
    };
    addButton(tr("Set In"), [this] { setIn(); });
    addButton(tr("Set Out"), [this] { setOut(); });
    addButton(tr("New Clip"), [this] { newClip(); });
    addButton(tr("Delete"), [this] {
        if (m_table->currentRow() >= 0) {
            m_table->removeRow(m_table->currentRow());
        }
    });
    addButton(tr("Save"), [this] { save(); });
    buttons->addStretch(1);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(4, 4, 4, 4);
    layout->addLayout(buttons);
    layout->addWidget(m_table);

    connect(m_table, &QTableWidget::cellDoubleClicked, this, [this](int row, int column) {
        if (column > 1) {
            return;
        }
        const QTableWidgetItem* item = m_table->item(row, column);
        const double time = item ? parseTime(item->text()) : -1.0;
        if (time >= 0.0) {
            emit seekRequested(time);
        }
    });
    // Times are edited with F2; a double click jumps to them.
    m_table->setEditTriggers(QAbstractItemView::EditKeyPressed | QAbstractItemView::AnyKeyPressed);
}

QString EdlWidget::formatTime(double seconds)
{
    const qint64 total = qint64(std::llround(std::max(seconds, 0.0) * 1000.0));
    // Same notation as the Windows version: "hh:mm:ss,mmm"
    return QStringLiteral("%1:%2:%3,%4")
           .arg(total / 3600000, 2, 10, QLatin1Char('0'))
           .arg(total / 60000 % 60, 2, 10, QLatin1Char('0'))
           .arg(total / 1000 % 60, 2, 10, QLatin1Char('0'))
           .arg(total % 1000, 3, 10, QLatin1Char('0'));
}

double EdlWidget::parseTime(const QString& text)
{
    static const QRegularExpression pattern(QStringLiteral("^\\s*(\\d+):(\\d+):(\\d+)(?:[.,](\\d{1,3}))?\\s*$"));
    const QRegularExpressionMatch match = pattern.match(text);
    if (!match.hasMatch()) {
        return -1.0;
    }
    const QString fraction = match.captured(4).leftJustified(3, QLatin1Char('0'));
    return match.captured(1).toInt() * 3600.0 + match.captured(2).toInt() * 60.0 + match.captured(3).toInt()
           + fraction.toInt() / 1000.0;
}

void EdlWidget::setMediaFile(const QString& path)
{
    m_table->setRowCount(0);
    m_fileName = path.isEmpty() ? QString() : path + QStringLiteral(".edl");
    QFile file(m_fileName);
    if (m_fileName.isEmpty() || !file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return;
    }
    QTextStream stream(&file);
    while (!stream.atEnd()) {
        const QStringList fields = stream.readLine().split(QLatin1Char('\t'));
        if (fields.size() < 2 || parseTime(fields[0]) < 0.0) {
            continue;
        }
        const int row = m_table->rowCount();
        m_table->insertRow(row);
        for (int column = 0; column < 3 && column < fields.size(); column++) {
            setCell(row, column, fields[column]);
        }
    }
}

void EdlWidget::setCell(int row, int column, const QString& text)
{
    QTableWidgetItem* item = m_table->item(row, column);
    if (!item) {
        item = new QTableWidgetItem;
        m_table->setItem(row, column, item);
    }
    item->setText(text);
}

int EdlWidget::currentOrNewRow()
{
    if (m_table->currentRow() < 0) {
        m_table->insertRow(m_table->rowCount());
        m_table->setCurrentCell(m_table->rowCount() - 1, 0);
    }
    return m_table->currentRow();
}

void EdlWidget::setIn()
{
    setCell(currentOrNewRow(), 0, formatTime(m_position));
}

void EdlWidget::setOut()
{
    setCell(currentOrNewRow(), 1, formatTime(m_position));
}

// Closes the current clip at the playback position and starts the next one.
void EdlWidget::newClip()
{
    const int current = m_table->currentRow();
    if (current >= 0 && (!m_table->item(current, 1) || m_table->item(current, 1)->text().isEmpty())) {
        setCell(current, 1, formatTime(m_position));
    }
    const int row = m_table->rowCount();
    m_table->insertRow(row);
    setCell(row, 0, formatTime(m_position));
    m_table->setCurrentCell(row, 0);
}

bool EdlWidget::save()
{
    QFile file(m_fileName);
    if (m_fileName.isEmpty() || !file.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Truncate)) {
        emit message(tr("The edit list could not be saved."));
        return false;
    }
    QTextStream stream(&file);
    for (int row = 0; row < m_table->rowCount(); row++) {
        const auto text = [this, row](int column) {
            const QTableWidgetItem* item = m_table->item(row, column);
            return item ? item->text().trimmed().remove(QLatin1Char('\t')) : QString();
        };
        if (parseTime(text(0)) < 0.0 || parseTime(text(1)) < 0.0) {
            continue; // incomplete clip
        }
        // The two trailing fields (user, hot folder) are not used here.
        stream << text(0) << '\t' << text(1) << '\t' << text(2) << "\t\t\n";
    }
    emit message(tr("Edit list saved: %1").arg(m_fileName.section(QLatin1Char('/'), -1)));
    return true;
}
