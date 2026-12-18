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

#include <QDialog>

class QLabel;
class QLineEdit;
class QNetworkAccessManager;
class QNetworkReply;
class QPushButton;
class QTableWidget;

// Searches the OpenSubtitles.com database (REST API v1) for subtitles of the
// playing file and downloads the selected one next to it. The service only
// answers requests that carry an API key, which the user has to register for
// and enter in the options.
class SubtitleDownloadDialog : public QDialog
{
    Q_OBJECT

public:
    SubtitleDownloadDialog(const QString& mediaPath, const QString& apiKey, const QStringList& languages,
                           QWidget* parent = nullptr);

    // Path of the downloaded subtitle file (empty until one was saved).
    QString downloadedFile() const { return m_downloadedFile; }

    // Hash used by the service to identify a release: file size plus the
    // sums of the first and the last 64 KiB. Empty if the file is too small.
    static QString movieHash(const QString& path);

private:
    void search();
    void download();
    void fetchFile(const QUrl& link, const QString& language);
    QNetworkReply* send(const QString& path, const QByteArray& body = QByteArray());
    // Returns the error text of a finished reply, empty on success.
    QString replyError(QNetworkReply* reply, const QByteArray& data) const;
    void setBusy(bool busy, const QString& status = QString());

    QString m_mediaPath;
    QString m_apiKey;
    QString m_baseUrl;
    QString m_downloadedFile;

    QNetworkAccessManager* m_network = nullptr;
    QLineEdit* m_query = nullptr;
    QLineEdit* m_languages = nullptr;
    QTableWidget* m_results = nullptr;
    QPushButton* m_searchButton = nullptr;
    QPushButton* m_downloadButton = nullptr;
    QLabel* m_status = nullptr;
};
