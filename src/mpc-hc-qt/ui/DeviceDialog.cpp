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

#include "DeviceDialog.h"

#include <QAudioDevice>
#include <QCameraDevice>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMap>
#include <QMediaDevices>
#include <QUrl>
#include <QUrlQuery>

namespace
{
    const QLatin1String kScheme("avdevice://");
}

DeviceDialog::DeviceDialog(QWidget* parent)
    : QDialog(parent)
{
    setWindowTitle(tr("Open Device"));

    m_video = new QComboBox;
    m_video->addItem(tr("None"));
    m_audio = new QComboBox;
    m_audio->addItem(tr("None"));

#ifdef Q_OS_MACOS
    // AVFoundation addresses devices by name; it only accepts the frame
    // rates and sizes a device reports, so take them from its format list.
    for (const QCameraDevice& camera : QMediaDevices::videoInputs()) {
        QSize size;
        double rate = 0.0;
        for (const QCameraFormat& format : camera.videoFormats()) {
            const QSize candidate = format.resolution();
            if (candidate.width() > 1920 || candidate.height() > 1080) {
                continue;
            }
            if (candidate.width() * candidate.height() > size.width() * size.height()
                    || (candidate == size && format.maxFrameRate() > rate)) {
                size = candidate;
                rate = format.maxFrameRate();
            }
        }
        QString options;
        if (size.isValid() && rate > 0.0) {
            options = QStringLiteral("video_size=%1x%2:framerate=%3").arg(size.width()).arg(size.height()).arg(rate, 0, 'g', 6);
        }
        m_video->addItem(camera.description(), QStringList { camera.description(), options });
    }
    for (const QAudioDevice& input : QMediaDevices::audioInputs()) {
        m_audio->addItem(input.description(), input.description());
    }
#else
    // Video4Linux devices; their names come from sysfs.
    const QStringList nodes = QDir(QStringLiteral("/dev")).entryList({ QStringLiteral("video*") }, QDir::System, QDir::Name);
    for (const QString& node : nodes) {
        QString name = node;
        QFile file(QStringLiteral("/sys/class/video4linux/%1/name").arg(node));
        if (file.open(QIODevice::ReadOnly)) {
            name = QStringLiteral("%1 (%2)").arg(QString::fromUtf8(file.readAll()).trimmed(), node);
        }
        m_video->addItem(name, QStringList { QStringLiteral("/dev/") + node, QString() });
    }
    for (const QAudioDevice& input : QMediaDevices::audioInputs()) {
        m_audio->addItem(input.description(), QString::fromUtf8(input.id()));
    }
#endif

    m_format = new QLineEdit;
    m_device = new QLineEdit;
    m_options = new QLineEdit;
    m_options->setPlaceholderText(QStringLiteral("video_size=1280x720:framerate=30"));

    auto* form = new QFormLayout;
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->addRow(tr("Video:"), m_video);
    form->addRow(tr("Audio:"), m_audio);
#ifndef Q_OS_MACOS
    auto* note = new QLabel(tr("Video and audio devices cannot be opened together: the audio device is used when no video device is selected."));
    note->setWordWrap(true);
    form->addRow(note);
#endif
    form->addRow(tr("FFmpeg input device:"), m_format);
    form->addRow(tr("Device:"), m_device);
    form->addRow(tr("Options:"), m_options);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Open | QDialogButtonBox::Cancel);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    form->addRow(buttons);
    setLayout(form);
    setMinimumWidth(480);

    connect(m_video, &QComboBox::currentIndexChanged, this, &DeviceDialog::updateFields);
    connect(m_audio, &QComboBox::currentIndexChanged, this, &DeviceDialog::updateFields);
    if (m_video->count() > 1) {
        m_video->setCurrentIndex(1);
    }
    updateFields();
}

void DeviceDialog::updateFields()
{
    const QStringList video = m_video->currentData().toStringList();
    const QString audio = m_audio->currentData().toString();
#ifdef Q_OS_MACOS
    m_format->setText(QStringLiteral("avfoundation"));
    if (video.isEmpty() && audio.isEmpty()) {
        m_device->clear();
    } else {
        m_device->setText(QStringLiteral("%1:%2").arg(video.isEmpty() ? QStringLiteral("none") : video.value(0),
                                                      audio.isEmpty() ? QStringLiteral("none") : audio));
    }
    m_options->setText(video.value(1));
#else
    if (!video.isEmpty()) {
        m_format->setText(QStringLiteral("v4l2"));
        m_device->setText(video.value(0));
    } else if (!audio.isEmpty()) {
        m_format->setText(QStringLiteral("pulse"));
        m_device->setText(audio);
    } else {
        m_format->setText(QStringLiteral("v4l2"));
        m_device->clear();
    }
    m_options->clear();
#endif
}

QString DeviceDialog::url() const
{
    const QString format = m_format->text().trimmed();
    const QString device = m_device->text().trimmed();
    if (format.isEmpty() || device.isEmpty()) {
        return QString();
    }
    QString result = kScheme + format + QLatin1Char('/') + QString::fromLatin1(QUrl::toPercentEncoding(device));
    QUrlQuery query;
    const QStringList options = m_options->text().split(QLatin1Char(':'), Qt::SkipEmptyParts);
    for (const QString& option : options) {
        const int separator = int(option.indexOf(QLatin1Char('=')));
        if (separator > 0) {
            query.addQueryItem(option.left(separator).trimmed(), option.mid(separator + 1).trimmed());
        }
    }
    if (!query.isEmpty()) {
        result += QLatin1Char('?') + query.toString(QUrl::FullyEncoded);
    }
    return result;
}

bool DeviceDialog::isDeviceUrl(const QString& url)
{
    return url.startsWith(kScheme);
}

bool DeviceDialog::parseUrl(const QString& url, QByteArray& format, QString& device, QMap<QString, QString>& options)
{
    if (!isDeviceUrl(url)) {
        return false;
    }
    QString rest = url.mid(kScheme.size());
    QString queryText;
    const int queryStart = int(rest.indexOf(QLatin1Char('?')));
    if (queryStart >= 0) {
        queryText = rest.mid(queryStart + 1);
        rest.truncate(queryStart);
    }
    const int slash = int(rest.indexOf(QLatin1Char('/')));
    if (slash <= 0) {
        return false;
    }
    format = rest.left(slash).toLatin1();
    device = QUrl::fromPercentEncoding(rest.mid(slash + 1).toLatin1());
    const QUrlQuery query(queryText);
    const auto items = query.queryItems(QUrl::FullyDecoded);
    for (const auto& item : items) {
        options.insert(item.first, item.second);
    }
    return !device.isEmpty();
}
