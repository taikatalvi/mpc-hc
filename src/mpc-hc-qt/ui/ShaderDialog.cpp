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

#include "ShaderDialog.h"

#include <QComboBox>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QStandardPaths>
#include <QUrl>
#include <QVBoxLayout>

namespace Shaders
{
    QString userDirectory()
    {
        return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/Shaders");
    }

    QStringList available()
    {
        QStringList result;
        const QStringList filter { QStringLiteral("*.glsl") };
        for (const QString& directory : { QStringLiteral(":/shaders"), userDirectory() }) {
            for (const QFileInfo& info : QDir(directory).entryInfoList(filter, QDir::Files)) {
                if (!result.contains(info.completeBaseName())) {
                    result << info.completeBaseName();
                }
            }
        }
        result.sort(Qt::CaseInsensitive);
        return result;
    }

    QString load(const QString& name)
    {
        // Names come from the settings file: keep them inside the folders.
        if (name.isEmpty() || name.contains(QLatin1Char('/')) || name.contains(QLatin1Char('\\'))) {
            return QString();
        }
        for (const QString& directory : { userDirectory(), QStringLiteral(":/shaders") }) {
            QFile file(directory + QLatin1Char('/') + name + QStringLiteral(".glsl"));
            if (file.open(QIODevice::ReadOnly)) {
                return QString::fromUtf8(file.readAll());
            }
        }
        return QString();
    }
}

ShaderDialog::ShaderDialog(const Settings& settings, QWidget* parent)
    : QDialog(parent)
    , m_presetMap(settings.shaderPresets)
{
    setWindowTitle(tr("Shaders"));

    m_available = new QListWidget;
    auto* availableBox = new QGroupBox(tr("Shaders"));
    auto* availableLayout = new QVBoxLayout(availableBox);
    availableLayout->addWidget(m_available);
    auto* openFolder = new QPushButton(tr("Open Shader Folder"));
    availableLayout->addWidget(openFolder);
    connect(openFolder, &QPushButton::clicked, this, [] {
        QDir().mkpath(Shaders::userDirectory());
        QDesktopServices::openUrl(QUrl::fromLocalFile(Shaders::userDirectory()));
    });
    auto* refresh = new QPushButton(tr("Refresh"));
    availableLayout->addWidget(refresh);
    connect(refresh, &QPushButton::clicked, this, [this] {
        fillAvailable();
        // Picks up files edited in the meantime.
        emit changed();
    });

    auto* presetBox = new QGroupBox(tr("Shader presets"));
    auto* presetLayout = new QHBoxLayout(presetBox);
    m_presets = new QComboBox;
    m_presets->setEditable(true);
    m_presets->setInsertPolicy(QComboBox::NoInsert);
    m_presets->addItems(m_presetMap.keys());
    m_presets->setCurrentText(settings.shaderPreset);
    auto* load = new QPushButton(tr("Load"));
    auto* save = new QPushButton(tr("Save"));
    auto* remove = new QPushButton(tr("Delete"));
    presetLayout->addWidget(m_presets, 1);
    presetLayout->addWidget(load);
    presetLayout->addWidget(save);
    presetLayout->addWidget(remove);
    connect(load, &QPushButton::clicked, this, [this] { loadPreset(m_presets->currentText().trimmed()); });
    connect(m_presets, &QComboBox::activated, this, [this] { loadPreset(m_presets->currentText().trimmed()); });
    connect(save, &QPushButton::clicked, this, &ShaderDialog::savePreset);
    connect(remove, &QPushButton::clicked, this, &ShaderDialog::deletePreset);

    m_log = new QPlainTextEdit;
    m_log->setReadOnly(true);
    m_log->setMaximumHeight(90);
    m_log->setVisible(false);

    auto* note = new QLabel(tr("Shaders contain special effects which can be added to the video rendering process.")
                            + QLatin1Char(' ')
                            + tr("Double-click a shader to add it to the pre-resize list. "
                                 "Own shaders are GLSL files (*.glsl) in the shader folder."));
    note->setWordWrap(true);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto* grid = new QGridLayout(this);
    grid->addWidget(note, 0, 0, 1, 2);
    grid->addWidget(availableBox, 1, 0, 2, 1);
    grid->addWidget(createActiveList(tr("Active pre-resize shaders"), m_preResize), 1, 1);
    grid->addWidget(createActiveList(tr("Active post-resize shaders"), m_postResize), 2, 1);
    grid->addWidget(presetBox, 3, 0, 1, 2);
    grid->addWidget(m_log, 4, 0, 1, 2);
    grid->addWidget(buttons, 5, 0, 1, 2);
    resize(680, 560);

    connect(m_available, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem * item) {
        m_preResize->addItem(item->text());
        emit changed();
    });

    fillAvailable();
    setLists(settings.shadersPre, settings.shadersPost);
}

// A list of active shaders with the buttons that edit it.
QWidget* ShaderDialog::createActiveList(const QString& title, QListWidget*& list)
{
    auto* box = new QGroupBox(title);
    auto* layout = new QHBoxLayout(box);
    list = new QListWidget;
    QListWidget* target = list;
    layout->addWidget(list, 1);

    auto* column = new QVBoxLayout;
    auto* add = new QPushButton(tr("Add"));
    auto* remove = new QPushButton(tr("Remove"));
    auto* up = new QPushButton(tr("Up"));
    auto* down = new QPushButton(tr("Down"));
    for (QPushButton* button : { add, remove, up, down }) {
        column->addWidget(button);
    }
    column->addStretch(1);
    layout->addLayout(column);

    connect(add, &QPushButton::clicked, this, [this, target] {
        if (const QListWidgetItem* item = m_available->currentItem()) {
            target->addItem(item->text());
            target->setCurrentRow(target->count() - 1);
            emit changed();
        }
    });
    connect(remove, &QPushButton::clicked, this, [this, target] {
        if (target->currentRow() >= 0) {
            delete target->takeItem(target->currentRow());
            emit changed();
        }
    });
    const auto move = [this, target](int delta) {
        const int row = target->currentRow();
        const int destination = row + delta;
        if (row < 0 || destination < 0 || destination >= target->count()) {
            return;
        }
        QListWidgetItem* item = target->takeItem(row);
        target->insertItem(destination, item);
        target->setCurrentRow(destination);
        emit changed();
    };
    connect(up, &QPushButton::clicked, this, [move] { move(-1); });
    connect(down, &QPushButton::clicked, this, [move] { move(1); });
    return box;
}

void ShaderDialog::fillAvailable()
{
    const QString current = m_available->currentItem() ? m_available->currentItem()->text() : QString();
    m_available->clear();
    m_available->addItems(Shaders::available());
    const QList<QListWidgetItem*> matches = m_available->findItems(current, Qt::MatchExactly);
    if (!matches.isEmpty()) {
        m_available->setCurrentItem(matches.first());
    } else if (m_available->count() > 0) {
        m_available->setCurrentRow(0);
    }
}

void ShaderDialog::setLists(const QStringList& preResize, const QStringList& postResize)
{
    m_preResize->clear();
    m_preResize->addItems(preResize);
    m_postResize->clear();
    m_postResize->addItems(postResize);
}

QStringList ShaderDialog::names(const QListWidget* list) const
{
    QStringList result;
    for (int row = 0; row < list->count(); row++) {
        result << list->item(row)->text();
    }
    return result;
}

void ShaderDialog::savePreset()
{
    const QString name = m_presets->currentText().trimmed();
    if (name.isEmpty()) {
        return;
    }
    QVariantMap preset;
    preset.insert(QStringLiteral("pre"), names(m_preResize));
    preset.insert(QStringLiteral("post"), names(m_postResize));
    m_presetMap.insert(name, preset);
    if (m_presets->findText(name) < 0) {
        m_presets->addItem(name);
    }
    m_presets->setCurrentText(name);
}

void ShaderDialog::deletePreset()
{
    const QString name = m_presets->currentText().trimmed();
    m_presetMap.remove(name);
    const int index = m_presets->findText(name);
    if (index >= 0) {
        m_presets->removeItem(index);
    }
    m_presets->setCurrentText(QString());
}

void ShaderDialog::loadPreset(const QString& name)
{
    if (!m_presetMap.contains(name)) {
        return;
    }
    const QVariantMap preset = m_presetMap.value(name).toMap();
    setLists(preset.value(QStringLiteral("pre")).toStringList(), preset.value(QStringLiteral("post")).toStringList());
    emit changed();
}

void ShaderDialog::store(Settings& settings) const
{
    settings.shadersPre = names(m_preResize);
    settings.shadersPost = names(m_postResize);
    settings.shaderPresets = m_presetMap;
    // The preset stays "current" only while the lists still match it.
    const QString name = m_presets->currentText().trimmed();
    const QVariantMap preset = m_presetMap.value(name).toMap();
    const bool matches = m_presetMap.contains(name)
                         && preset.value(QStringLiteral("pre")).toStringList() == settings.shadersPre
                         && preset.value(QStringLiteral("post")).toStringList() == settings.shadersPost;
    settings.shaderPreset = matches ? name : QString();
}

void ShaderDialog::setLog(const QString& log)
{
    m_log->setPlainText(log);
    m_log->setVisible(!log.isEmpty());
}
