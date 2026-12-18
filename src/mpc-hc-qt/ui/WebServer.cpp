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

#include "WebServer.h"

#include <QHostAddress>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUrl>

namespace
{
    QString timeString(qint64 ms)
    {
        const qint64 total = ms / 1000;
        return QStringLiteral("%1:%2:%3")
               .arg(total / 3600, 2, 10, QLatin1Char('0'))
               .arg((total / 60) % 60, 2, 10, QLatin1Char('0'))
               .arg(total % 60, 2, 10, QLatin1Char('0'));
    }

    QString jsString(QString text)
    {
        text.replace(QLatin1Char('\\'), QStringLiteral("\\\\")).replace(QLatin1Char('"'), QStringLiteral("\\\""));
        return text;
    }

    const char* kIndexPage = R"HTML(<!DOCTYPE html>
<html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">
<title>MPC-HC Web Interface</title>
<style>
body { font-family: sans-serif; background: #202020; color: #e0e0e0; max-width: 640px; margin: 1em auto; padding: 0 1em; }
button { font-size: 1.1em; margin: 2px; padding: 6px 12px; }
#bar { width: 100%; }
#file { font-weight: bold; word-break: break-all; }
img { max-width: 100%; margin-top: 1em; }
</style></head><body>
<p id="file"></p>
<p><span id="state"></span> &nbsp; <span id="pos"></span> / <span id="dur"></span></p>
<input id="bar" type="range" min="0" max="1000" value="0">
<p>
<button onclick="cmd(921)">&#9198;</button>
<button onclick="cmd(901)">&#9194;</button>
<button onclick="cmd(889)">&#9199;</button>
<button onclick="cmd(890)">&#9209;</button>
<button onclick="cmd(902)">&#9193;</button>
<button onclick="cmd(922)">&#9197;</button>
</p>
<p>
<button onclick="cmd(908)">Vol -</button>
<button onclick="cmd(909)">Mute</button>
<button onclick="cmd(907)">Vol +</button>
<button onclick="cmd(830)">Fullscreen</button>
<span id="vol"></span>
</p>
<img id="shot" alt="">
<script>
var dragging = false;
function cmd(id, extra) { fetch('/command.html?wm_command=' + id + (extra || '')).then(update); }
function OnStatus(file, state, pos, posText, dur, durText, muted, volume, path) {
    document.getElementById('file').textContent = file;
    document.getElementById('state').textContent = state;
    document.getElementById('pos').textContent = posText;
    document.getElementById('dur').textContent = durText;
    document.getElementById('vol').textContent = muted ? 'muted' : volume + '%';
    if (!dragging) { document.getElementById('bar').value = dur > 0 ? Math.round(pos * 1000 / dur) : 0; }
}
function update() { fetch('/status.html').then(function (r) { return r.text(); }).then(function (t) { eval(t); }); }
var bar = document.getElementById('bar');
bar.addEventListener('input', function () { dragging = true; });
bar.addEventListener('change', function () { dragging = false; cmd(-1, '&percent=' + bar.value / 10); });
setInterval(update, 1000);
setInterval(function () { document.getElementById('shot').src = '/snapshot.jpg?' + Date.now(); }, 5000);
update();
</script></body></html>
)HTML";
}

WebServer::WebServer(QObject* parent)
    : QObject(parent)
    , m_server(new QTcpServer(this))
{
    connect(m_server, &QTcpServer::newConnection, this, [this] {
        while (QTcpSocket* socket = m_server->nextPendingConnection()) {
            handleConnection(socket);
        }
    });
}

bool WebServer::start(quint16 port, bool localOnly)
{
    stop();
    return m_server->listen(localOnly ? QHostAddress(QHostAddress::LocalHost) : QHostAddress(QHostAddress::Any), port);
}

void WebServer::stop()
{
    m_server->close();
}

bool WebServer::isRunning() const
{
    return m_server->isListening();
}

quint16 WebServer::port() const
{
    return m_server->serverPort();
}

void WebServer::handleConnection(QTcpSocket* socket)
{
    connect(socket, &QTcpSocket::disconnected, this, [this, socket] {
        m_buffers.remove(socket);
        socket->deleteLater();
    });
    connect(socket, &QTcpSocket::readyRead, this, [this, socket] {
        QByteArray& buffer = m_buffers[socket];
        buffer += socket->readAll();
        if (buffer.size() > 64 * 1024) {
            socket->abort();
            return;
        }
        const qsizetype headerEnd = buffer.indexOf("\r\n\r\n");
        if (headerEnd < 0) {
            return;
        }
        // Wait for the body of POST requests.
        qsizetype contentLength = 0;
        const QList<QByteArray> lines = buffer.left(headerEnd).split('\n');
        for (const QByteArray& line : lines) {
            if (line.toLower().startsWith("content-length:")) {
                contentLength = line.mid(15).trimmed().toLongLong();
            }
        }
        if (buffer.size() < headerEnd + 4 + contentLength) {
            return;
        }
        const QByteArray request = buffer;
        buffer.clear();
        processRequest(socket, request);
    });
}

void WebServer::respond(QTcpSocket* socket, int code, const QByteArray& contentType, const QByteArray& body)
{
    QByteArray header = "HTTP/1.1 " + QByteArray::number(code) + (code == 200 ? " OK" : code == 404 ? " Not Found" : " Error") + "\r\n";
    header += "Content-Type: " + contentType + "\r\n";
    header += "Content-Length: " + QByteArray::number(body.size()) + "\r\n";
    header += "Cache-Control: no-cache\r\nConnection: close\r\n\r\n";
    socket->write(header);
    socket->write(body);
    socket->disconnectFromHost();
}

void WebServer::processRequest(QTcpSocket* socket, const QByteArray& request)
{
    const qsizetype headerEnd = request.indexOf("\r\n\r\n");
    const QList<QByteArray> requestLine = request.left(request.indexOf("\r\n")).split(' ');
    if (requestLine.size() < 2) {
        respond(socket, 400, "text/plain", "Bad request");
        return;
    }
    const QByteArray method = requestLine[0];
    const QUrl url = QUrl::fromEncoded(requestLine[1]);
    const QString path = url.path();
    QUrlQuery query(url);
    if (method == "POST") {
        // Form fields override / extend the query string.
        const QUrlQuery body(QString::fromUtf8(request.mid(headerEnd + 4)));
        for (const auto& item : body.queryItems(QUrl::FullyDecoded)) {
            query.removeAllQueryItems(item.first);
            query.addQueryItem(item.first, item.second);
        }
    } else if (method != "GET") {
        respond(socket, 405, "text/plain", "Method not allowed");
        return;
    }

    const Status status = statusProvider ? statusProvider() : Status();

    if (path == QLatin1String("/") || path == QLatin1String("/index.html") || path == QLatin1String("/controls.html")) {
        respond(socket, 200, "text/html; charset=utf-8", kIndexPage);
    } else if (path == QLatin1String("/status.html")) {
        const QString body = QStringLiteral("OnStatus(\"%1\", \"%2\", %3, \"%4\", %5, \"%6\", %7, %8, \"%9\")")
                             .arg(jsString(status.file), jsString(status.stateText))
                             .arg(status.positionMs)
                             .arg(timeString(status.positionMs))
                             .arg(status.durationMs)
                             .arg(timeString(status.durationMs))
                             .arg(status.muted ? 1 : 0)
                             .arg(status.volume)
                             .arg(jsString(status.filePath));
        respond(socket, 200, "text/html; charset=utf-8", body.toUtf8());
    } else if (path == QLatin1String("/variables.html")) {
        QString body = QStringLiteral("<!DOCTYPE html>\n<html><head><meta charset=\"utf-8\"><title>MPC-HC WebServer - Variables</title></head><body>\n");
        const auto add = [&body](const char* id, const QString & value) {
            body += QStringLiteral("<p id=\"%1\">%2</p>\n").arg(QString::fromLatin1(id), value.toHtmlEscaped());
        };
        add("file", status.file);
        add("filepath", status.filePath);
        add("state", QString::number(status.state));
        add("statestring", status.stateText);
        add("position", QString::number(status.positionMs));
        add("positionstring", timeString(status.positionMs));
        add("duration", QString::number(status.durationMs));
        add("durationstring", timeString(status.durationMs));
        add("volumelevel", QString::number(status.volume));
        add("muted", QString::number(status.muted ? 1 : 0));
        add("playbackrate", QString::number(status.rate, 'f', 2));
        add("version", status.version);
        body += QStringLiteral("</body></html>\n");
        respond(socket, 200, "text/html; charset=utf-8", body.toUtf8());
    } else if (path == QLatin1String("/command.html")) {
        bool ok = false;
        const int command = query.queryItemValue(QStringLiteral("wm_command")).toInt(&ok);
        if (ok && commandHandler && commandHandler(command, query)) {
            respond(socket, 200, "text/plain", "OK");
        } else {
            respond(socket, 400, "text/plain", "Unknown command");
        }
    } else if (path == QLatin1String("/snapshot.jpg")) {
        const QByteArray image = snapshotProvider ? snapshotProvider() : QByteArray();
        if (image.isEmpty()) {
            respond(socket, 404, "text/plain", "No video");
        } else {
            respond(socket, 200, "image/jpeg", image);
        }
    } else {
        respond(socket, 404, "text/plain", "Not found");
    }
}
