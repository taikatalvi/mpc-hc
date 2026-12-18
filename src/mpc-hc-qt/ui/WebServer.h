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

#include <QByteArray>
#include <QHash>
#include <QObject>
#include <QString>
#include <QUrlQuery>

#include <functional>

class QTcpServer;
class QTcpSocket;

// Small HTTP server for remote control, compatible with the web interface of
// the Windows version: /status.html, /variables.html, /command.html (with
// the original wm_command numbers) and /snapshot.jpg, plus a controls page.
class WebServer : public QObject
{
    Q_OBJECT

public:
    struct Status {
        QString file;       // display name
        QString filePath;
        int state = -1;     // -1: no file, 0: stopped, 1: paused, 2: playing
        QString stateText;
        qint64 positionMs = 0;
        qint64 durationMs = 0;
        int volume = 0;
        bool muted = false;
        double rate = 1.0;
        QString version;
    };

    explicit WebServer(QObject* parent = nullptr);

    // Starts listening; returns false if the port is taken.
    bool start(quint16 port, bool localOnly);
    void stop();
    bool isRunning() const;
    quint16 port() const;

    std::function<Status()> statusProvider;
    // Executes a command; the query carries extra arguments (position,
    // percent, volume). Returns false for unknown commands.
    std::function<bool(int command, const QUrlQuery& query)> commandHandler;
    std::function<QByteArray()> snapshotProvider;

private:
    void handleConnection(QTcpSocket* socket);
    void processRequest(QTcpSocket* socket, const QByteArray& request);
    void respond(QTcpSocket* socket, int code, const QByteArray& contentType, const QByteArray& body);

    QTcpServer* m_server;
    QHash<QTcpSocket*, QByteArray> m_buffers;
};
