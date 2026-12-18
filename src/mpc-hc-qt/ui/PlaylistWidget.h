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

#include <QListWidget>
#include <QStringList>
#include <QWidget>

// Playlist panel: ordered list of files/URLs with the usual editing commands.
class PlaylistWidget : public QWidget
{
    Q_OBJECT

public:
    explicit PlaylistWidget(QWidget* parent = nullptr);

    void setItems(const QStringList& urls);
    void addItems(const QStringList& urls);
    QStringList items() const;
    int count() const { return m_list->count(); }
    QString urlAt(int index) const;

    int currentIndex() const { return m_current; }
    void setCurrentIndex(int index);

    // Index to play after / before the current one, -1 if there is none.
    int nextIndex(bool wrap) const;
    int previousIndex(bool wrap) const;

    bool shuffle() const { return m_shuffle; }

    bool loadPlaylist(const QString& path);
    bool savePlaylist(const QString& path) const;

    static bool isPlaylistFile(const QString& path);
    static QString displayName(const QString& url);

signals:
    void activated(int index);
    void addRequested();

protected:
    void contextMenuEvent(QContextMenuEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;

private:
    void removeSelected();
    void updateMarkers();
    void syncCurrentAfterMove();

    QListWidget* m_list;
    int m_current = -1;
    bool m_shuffle = false;
};
