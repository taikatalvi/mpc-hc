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

#include "PlaylistWidget.h"

#include <QContextMenuEvent>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QKeyEvent>
#include <QMenu>
#include <QRandomGenerator>
#include <QTextStream>
#include <QUrl>
#include <QVBoxLayout>

namespace
{
    constexpr int kUrlRole = Qt::UserRole;
    constexpr int kCurrentRole = Qt::UserRole + 1;
}

PlaylistWidget::PlaylistWidget(QWidget* parent)
    : QWidget(parent)
    , m_list(new QListWidget(this))
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(m_list);

    m_list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_list->setDragDropMode(QAbstractItemView::InternalMove);
    m_list->setDefaultDropAction(Qt::MoveAction);
    m_list->setAlternatingRowColors(true);
    m_list->setTextElideMode(Qt::ElideMiddle);
    m_list->setFocusPolicy(Qt::ClickFocus);
    setFocusProxy(m_list);
    setMinimumWidth(180);

    connect(m_list, &QListWidget::itemActivated, this, [this](QListWidgetItem * item) {
        emit activated(m_list->row(item));
    });
    connect(m_list->model(), &QAbstractItemModel::rowsMoved, this, &PlaylistWidget::syncCurrentAfterMove);
}

QString PlaylistWidget::displayName(const QString& url)
{
    const QUrl parsed(url);
    if (parsed.isValid() && !parsed.scheme().isEmpty() && parsed.scheme().length() > 1 && !parsed.isLocalFile()) {
        const QString name = parsed.fileName();
        return name.isEmpty() ? url : name;
    }
    return QFileInfo(parsed.isLocalFile() ? parsed.toLocalFile() : url).fileName();
}

bool PlaylistWidget::isPlaylistFile(const QString& path)
{
    const QString suffix = QFileInfo(path).suffix().toLower();
    return suffix == QLatin1String("m3u") || suffix == QLatin1String("m3u8") || suffix == QLatin1String("mpcpl");
}

void PlaylistWidget::setItems(const QStringList& urls)
{
    m_list->clear();
    m_current = -1;
    addItems(urls);
}

void PlaylistWidget::addItems(const QStringList& urls)
{
    for (const QString& url : urls) {
        auto* item = new QListWidgetItem(displayName(url), m_list);
        item->setData(kUrlRole, url);
        item->setToolTip(url);
    }
    updateMarkers();
}

QStringList PlaylistWidget::items() const
{
    QStringList urls;
    for (int i = 0; i < m_list->count(); i++) {
        urls << m_list->item(i)->data(kUrlRole).toString();
    }
    return urls;
}

QString PlaylistWidget::urlAt(int index) const
{
    if (index < 0 || index >= m_list->count()) {
        return QString();
    }
    return m_list->item(index)->data(kUrlRole).toString();
}

void PlaylistWidget::setCurrentIndex(int index)
{
    m_current = (index >= 0 && index < m_list->count()) ? index : -1;
    updateMarkers();
    if (m_current >= 0) {
        m_list->scrollToItem(m_list->item(m_current));
    }
}

int PlaylistWidget::nextIndex(bool wrap) const
{
    const int n = m_list->count();
    if (n == 0) {
        return -1;
    }
    if (m_shuffle && n > 1) {
        int index = m_current;
        while (index == m_current) {
            index = QRandomGenerator::global()->bounded(n);
        }
        return index;
    }
    if (m_current + 1 < n) {
        return m_current + 1;
    }
    return wrap ? 0 : -1;
}

int PlaylistWidget::previousIndex(bool wrap) const
{
    const int n = m_list->count();
    if (n == 0) {
        return -1;
    }
    if (m_current > 0) {
        return m_current - 1;
    }
    return wrap ? n - 1 : -1;
}

void PlaylistWidget::updateMarkers()
{
    for (int i = 0; i < m_list->count(); i++) {
        QListWidgetItem* item = m_list->item(i);
        QFont font = item->font();
        font.setBold(i == m_current);
        item->setFont(font);
        item->setData(kCurrentRole, i == m_current);
    }
}

void PlaylistWidget::syncCurrentAfterMove()
{
    // Items were reordered by drag and drop: find the playing one again.
    m_current = -1;
    for (int i = 0; i < m_list->count(); i++) {
        if (m_list->item(i)->data(kCurrentRole).toBool()) {
            m_current = i;
            break;
        }
    }
}

void PlaylistWidget::removeSelected()
{
    const QList<QListWidgetItem*> selected = m_list->selectedItems();
    for (QListWidgetItem* item : selected) {
        const int row = m_list->row(item);
        if (row == m_current) {
            m_current = -1;
        } else if (row < m_current) {
            m_current--;
        }
        delete item;
    }
    updateMarkers();
}

bool PlaylistWidget::loadPlaylist(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return false;
    }
    const QDir base = QFileInfo(path).dir();
    QStringList urls;
    QTextStream stream(&file);
    while (!stream.atEnd()) {
        QString line = stream.readLine().trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('#'))) {
            continue;
        }
        if (line.startsWith(QLatin1String("MPCPLAYLIST"))) {
            continue;
        }
        // "N,filename,path" entries of the native .mpcpl format
        const int marker = line.indexOf(QLatin1String(",filename,"));
        if (marker > 0) {
            line = line.mid(marker + 10);
        } else if (line.contains(QLatin1String(",type,")) || line.contains(QLatin1String(",label,"))) {
            continue;
        }
        const QUrl url(line);
        if (!url.scheme().isEmpty() && url.scheme().length() > 1) {
            urls << line;
        } else {
            line.replace(QLatin1Char('\\'), QLatin1Char('/'));
            urls << QDir::cleanPath(base.absoluteFilePath(line));
        }
    }
    if (urls.isEmpty()) {
        return false;
    }
    setItems(urls);
    return true;
}

bool PlaylistWidget::savePlaylist(const QString& path) const
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        return false;
    }
    QTextStream stream(&file);
    stream << "#EXTM3U\n";
    for (const QString& url : items()) {
        stream << url << '\n';
    }
    return true;
}

void PlaylistWidget::contextMenuEvent(QContextMenuEvent* event)
{
    QMenu menu(this);
    QAction* play = menu.addAction(tr("&Play"));
    play->setEnabled(m_list->currentItem() != nullptr);
    menu.addSeparator();
    QAction* add = menu.addAction(tr("&Add Files..."));
    QAction* remove = menu.addAction(tr("&Remove"));
    remove->setEnabled(!m_list->selectedItems().isEmpty());
    QAction* clear = menu.addAction(tr("&Clear"));
    menu.addSeparator();
    QAction* open = menu.addAction(tr("&Open Playlist..."));
    QAction* save = menu.addAction(tr("&Save As..."));
    save->setEnabled(m_list->count() > 0);
    menu.addSeparator();
    QAction* shuffle = menu.addAction(tr("S&huffle"));
    shuffle->setCheckable(true);
    shuffle->setChecked(m_shuffle);

    QAction* chosen = menu.exec(event->globalPos());
    if (chosen == play) {
        emit activated(m_list->currentRow());
    } else if (chosen == add) {
        emit addRequested();
    } else if (chosen == remove) {
        removeSelected();
    } else if (chosen == clear) {
        m_list->clear();
        m_current = -1;
    } else if (chosen == open) {
        const QString path = QFileDialog::getOpenFileName(this, tr("Open Playlist"), QString(),
                                                          tr("Playlists (*.m3u *.m3u8 *.mpcpl)"));
        if (!path.isEmpty() && loadPlaylist(path) && count() > 0) {
            emit activated(0);
        }
    } else if (chosen == save) {
        const QString path = QFileDialog::getSaveFileName(this, tr("Save Playlist"), QStringLiteral("playlist.m3u8"),
                                                          tr("M3U playlist (*.m3u8 *.m3u)"));
        if (!path.isEmpty()) {
            savePlaylist(path);
        }
    } else if (chosen == shuffle) {
        m_shuffle = shuffle->isChecked();
    }
}

void PlaylistWidget::keyPressEvent(QKeyEvent* event)
{
    if (event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace) {
        removeSelected();
        event->accept();
        return;
    }
    QWidget::keyPressEvent(event);
}
