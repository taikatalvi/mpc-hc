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

#include "SubtitleDownloadDialog.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPushButton>
#include <QStandardPaths>
#include <QTableWidget>
#include <QUrlQuery>
#include <QVBoxLayout>
#include <QtEndian>

namespace
{
    enum { FileIdRole = Qt::UserRole, LanguageRole };
}

SubtitleDownloadDialog::SubtitleDownloadDialog(const QString& mediaPath, const QString& apiKey,
                                               const QStringList& languages, QWidget* parent)
    : QDialog(parent)
    , m_mediaPath(mediaPath)
    , m_apiKey(apiKey.trimmed())
    , m_baseUrl(QStringLiteral("https://api.opensubtitles.com/api/v1"))
{
    setWindowTitle(tr("Download subtitles"));
    // Lets a test or a compatible service stand in for the real one.
    const QString overrideUrl = qEnvironmentVariable("MPC_HC_SUBTITLE_API");
    if (!overrideUrl.isEmpty()) {
        m_baseUrl = overrideUrl;
    }
    m_network = new QNetworkAccessManager(this);

    m_query = new QLineEdit(QFileInfo(mediaPath).completeBaseName());
    // The service wants two letter codes ("en,ru").
    QStringList codes;
    for (const QString& language : languages) {
        const QLocale locale(language);
        const QString code = locale.language() == QLocale::C ? language.left(2).toLower() : locale.name().left(2);
        if (!codes.contains(code)) {
            codes << code;
        }
    }
    m_languages = new QLineEdit(codes.join(QLatin1Char(',')));
    m_languages->setPlaceholderText(QStringLiteral("en,ru"));
    m_searchButton = new QPushButton(tr("Search"));
    m_searchButton->setDefault(true);

    auto* form = new QFormLayout;
    form->addRow(tr("Title:"), m_query);
    form->addRow(tr("Languages:"), m_languages);

    m_results = new QTableWidget(0, 4);
    m_results->setHorizontalHeaderLabels({ tr("Name"), tr("Language"), tr("Downloads"), tr("Match") });
    m_results->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_results->verticalHeader()->setVisible(false);
    m_results->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_results->setSelectionMode(QAbstractItemView::SingleSelection);
    m_results->setEditTriggers(QAbstractItemView::NoEditTriggers);

    m_status = new QLabel;
    m_status->setWordWrap(true);
    m_downloadButton = new QPushButton(tr("Download && Open"));
    m_downloadButton->setEnabled(false);
    auto* close = new QPushButton(tr("Close"));
    auto* bottom = new QHBoxLayout;
    bottom->addWidget(m_status, 1);
    bottom->addWidget(m_downloadButton);
    bottom->addWidget(close);

    auto* top = new QHBoxLayout;
    top->addLayout(form, 1);
    top->addWidget(m_searchButton, 0, Qt::AlignBottom);

    auto* layout = new QVBoxLayout(this);
    layout->addLayout(top);
    layout->addWidget(m_results, 1);
    layout->addLayout(bottom);
    resize(720, 460);

    connect(m_searchButton, &QPushButton::clicked, this, &SubtitleDownloadDialog::search);
    connect(m_query, &QLineEdit::returnPressed, this, &SubtitleDownloadDialog::search);
    connect(m_downloadButton, &QPushButton::clicked, this, &SubtitleDownloadDialog::download);
    connect(m_results, &QTableWidget::cellDoubleClicked, this, &SubtitleDownloadDialog::download);
    connect(m_results, &QTableWidget::itemSelectionChanged, this, [this] {
        m_downloadButton->setEnabled(m_results->currentRow() >= 0);
    });
    connect(close, &QPushButton::clicked, this, &QDialog::reject);

    if (m_apiKey.isEmpty()) {
        m_status->setText(tr("Enter your OpenSubtitles.com API key in Options > Subtitles first."));
        m_searchButton->setEnabled(false);
    }
}

QString SubtitleDownloadDialog::movieHash(const QString& path)
{
    const qint64 block = 65536;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() < block) {
        return QString();
    }
    quint64 hash = quint64(file.size());
    for (const qint64 offset : { qint64(0), file.size() - block }) {
        if (!file.seek(offset)) {
            return QString();
        }
        const QByteArray data = file.read(block);
        if (data.size() != block) {
            return QString();
        }
        for (qint64 i = 0; i < block; i += 8) {
            hash += qFromLittleEndian<quint64>(data.constData() + i);
        }
    }
    return QStringLiteral("%1").arg(hash, 16, 16, QLatin1Char('0'));
}

QNetworkReply* SubtitleDownloadDialog::send(const QString& path, const QByteArray& body)
{
    QNetworkRequest request(QUrl(m_baseUrl + path));
    request.setRawHeader("Api-Key", m_apiKey.toUtf8());
    request.setRawHeader("Accept", "application/json");
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("MPC-HC v%1").arg(QCoreApplication::applicationVersion()));
    request.setTransferTimeout(20000);
    if (body.isNull()) {
        return m_network->get(request);
    }
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    return m_network->post(request, body);
}

QString SubtitleDownloadDialog::replyError(QNetworkReply* reply, const QByteArray& data) const
{
    if (reply->error() == QNetworkReply::NoError) {
        return QString();
    }
    // The service explains refusals (bad key, quota) in a JSON message.
    const QJsonObject object = QJsonDocument::fromJson(data).object();
    QString message = object.value(QStringLiteral("message")).toString();
    if (message.isEmpty()) {
        const QJsonArray errors = object.value(QStringLiteral("errors")).toArray();
        message = errors.isEmpty() ? reply->errorString() : errors.first().toString();
    }
    return message;
}

void SubtitleDownloadDialog::setBusy(bool busy, const QString& status)
{
    m_searchButton->setEnabled(!busy && !m_apiKey.isEmpty());
    m_downloadButton->setEnabled(!busy && m_results->currentRow() >= 0);
    m_status->setText(status);
}

void SubtitleDownloadDialog::search()
{
    if (m_apiKey.isEmpty() || !m_searchButton->isEnabled()) {
        return;
    }
    QUrlQuery query;
    const QString languages = m_languages->text().remove(QLatin1Char(' ')).toLower();
    if (!languages.isEmpty()) {
        query.addQueryItem(QStringLiteral("languages"), languages);
    }
    const QString hash = movieHash(m_mediaPath);
    if (!hash.isEmpty()) {
        query.addQueryItem(QStringLiteral("moviehash"), hash);
    }
    const QString text = m_query->text().trimmed();
    if (!text.isEmpty()) {
        query.addQueryItem(QStringLiteral("query"), text);
    }
    setBusy(true, tr("Searching..."));
    QNetworkReply* reply = send(QStringLiteral("/subtitles?") + query.toString(QUrl::FullyEncoded));
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        const QByteArray data = reply->readAll();
        const QString error = replyError(reply, data);
        m_results->setRowCount(0);
        if (!error.isEmpty()) {
            setBusy(false, tr("Error: %1").arg(error));
            return;
        }
        const QJsonArray items = QJsonDocument::fromJson(data).object().value(QStringLiteral("data")).toArray();
        for (const QJsonValue& value : items) {
            const QJsonObject attributes = value.toObject().value(QStringLiteral("attributes")).toObject();
            const QJsonArray files = attributes.value(QStringLiteral("files")).toArray();
            if (files.isEmpty()) {
                continue;
            }
            const QJsonObject file = files.first().toObject();
            QString name = attributes.value(QStringLiteral("release")).toString();
            if (name.isEmpty()) {
                name = file.value(QStringLiteral("file_name")).toString();
            }
            const QString language = attributes.value(QStringLiteral("language")).toString();
            const int row = m_results->rowCount();
            m_results->insertRow(row);
            auto* nameItem = new QTableWidgetItem(name);
            nameItem->setData(FileIdRole, file.value(QStringLiteral("file_id")).toVariant().toLongLong());
            nameItem->setData(LanguageRole, language);
            m_results->setItem(row, 0, nameItem);
            m_results->setItem(row, 1, new QTableWidgetItem(language));
            m_results->setItem(row, 2, new QTableWidgetItem(QString::number(attributes.value(QStringLiteral("download_count")).toInt())));
            m_results->setItem(row, 3, new QTableWidgetItem(attributes.value(QStringLiteral("moviehash_match")).toBool()
                                                           ? tr("Exact") : QString()));
        }
        if (m_results->rowCount() > 0) {
            m_results->selectRow(0);
        }
        setBusy(false, tr("%n subtitle(s) found", nullptr, m_results->rowCount()));
    });
}

void SubtitleDownloadDialog::download()
{
    const int row = m_results->currentRow();
    if (row < 0 || !m_searchButton->isEnabled()) {
        return;
    }
    const QTableWidgetItem* item = m_results->item(row, 0);
    const QString language = item->data(LanguageRole).toString();
    QJsonObject body;
    body.insert(QStringLiteral("file_id"), item->data(FileIdRole).toLongLong());
    body.insert(QStringLiteral("sub_format"), QStringLiteral("srt"));
    setBusy(true, tr("Downloading..."));
    QNetworkReply* reply = send(QStringLiteral("/download"), QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [this, reply, language] {
        reply->deleteLater();
        const QByteArray data = reply->readAll();
        const QString error = replyError(reply, data);
        const QUrl link(QJsonDocument::fromJson(data).object().value(QStringLiteral("link")).toString());
        if (!error.isEmpty() || !link.isValid() || link.scheme().isEmpty()) {
            setBusy(false, tr("Error: %1").arg(error.isEmpty() ? tr("the service returned no download link") : error));
            return;
        }
        fetchFile(link, language);
    });
}

void SubtitleDownloadDialog::fetchFile(const QUrl& link, const QString& language)
{
    // Only fetch from where a web service can legitimately point.
    if (link.scheme() != QLatin1String("https") && link.scheme() != QLatin1String("http")) {
        setBusy(false, tr("Error: %1").arg(tr("the service returned no download link")));
        return;
    }
    QNetworkRequest request(link);
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("MPC-HC v%1").arg(QCoreApplication::applicationVersion()));
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setTransferTimeout(30000);
    QNetworkReply* reply = m_network->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, language] {
        reply->deleteLater();
        const QByteArray data = reply->readAll();
        if (reply->error() != QNetworkReply::NoError || data.isEmpty() || data.size() > 16 * 1024 * 1024) {
            setBusy(false, tr("Error: %1").arg(reply->errorString()));
            return;
        }
        // Next to the video if possible, so that it is found again later.
        const QFileInfo media(m_mediaPath);
        const QString suffix = language.isEmpty() ? QStringLiteral(".srt") : QStringLiteral(".%1.srt").arg(language);
        QStringList candidates { media.path() + QLatin1Char('/') + media.completeBaseName() + suffix };
        const QString fallback = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/Subtitles");
        QDir().mkpath(fallback);
        candidates << fallback + QLatin1Char('/') + media.completeBaseName() + suffix;
        for (const QString& path : candidates) {
            QFile file(path);
            if (file.open(QIODevice::WriteOnly) && file.write(data) == data.size()) {
                m_downloadedFile = path;
                accept();
                return;
            }
        }
        setBusy(false, tr("The subtitle file could not be saved."));
    });
}
