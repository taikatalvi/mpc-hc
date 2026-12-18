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

class QComboBox;
class QLineEdit;

// "Open Device": picks a camera / capture card and an audio input and turns
// them into an "avdevice://<format>/<device>?<options>" address that the
// main window opens through libavdevice. The three text fields show what is
// going to be opened and can be edited for devices the lists do not cover.
class DeviceDialog : public QDialog
{
    Q_OBJECT

public:
    explicit DeviceDialog(QWidget* parent = nullptr);

    QString url() const;

    static bool isDeviceUrl(const QString& url);
    // Splits a device address into the pieces libavdevice needs.
    static bool parseUrl(const QString& url, QByteArray& format, QString& device, QMap<QString, QString>& options);

private:
    void updateFields();

    QComboBox* m_video = nullptr;
    QComboBox* m_audio = nullptr;
    QLineEdit* m_format = nullptr;
    QLineEdit* m_device = nullptr;
    QLineEdit* m_options = nullptr;
};
