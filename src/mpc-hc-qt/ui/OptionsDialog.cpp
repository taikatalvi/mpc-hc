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

#include "OptionsDialog.h"

#include "PoTranslator.h"
#include "../core/PlayerCore.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFontComboBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QHeaderView>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QTabWidget>
#include <QTableWidget>
#include <QVBoxLayout>

OptionsDialog::OptionsDialog(const Settings& settings, const QList<ShortcutEntry>& shortcuts, QWidget* parent)
    : QDialog(parent)
    , m_settings(settings)
    , m_shortcuts(shortcuts)
{
    setWindowTitle(tr("Options"));

    auto* tabs = new QTabWidget(this);
    tabs->addTab(createPlayerPage(), tr("Player"));
    tabs->addTab(createPlaybackPage(), tr("Playback"));
    tabs->addTab(createAudioPage(), tr("Audio"));
    tabs->addTab(createVideoPage(), tr("Video"));
    tabs->addTab(createSubtitlesPage(), tr("Subtitles"));
    tabs->addTab(createWebPage(), tr("Web Interface"));
    tabs->addTab(createKeysPage(), tr("Keys"));

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto* layout = new QVBoxLayout(this);
    layout->addWidget(tabs);
    layout->addWidget(buttons);
    resize(640, 520);
}

QWidget* OptionsDialog::createPlayerPage()
{
    auto* page = new QWidget;
    auto* form = new QFormLayout(page);

    m_rememberPosition = new QCheckBox(tr("Remember file position"));
    m_rememberPosition->setChecked(m_settings.rememberPosition);
    m_keepHistory = new QCheckBox(tr("Keep history of recently opened files"));
    m_keepHistory->setChecked(m_settings.keepHistory);
    m_showOsd = new QCheckBox(tr("Show OSD"));
    m_showOsd->setChecked(m_settings.showOsd);
    m_launchFullscreen = new QCheckBox(tr("Launch files in fullscreen"));
    m_launchFullscreen->setChecked(m_settings.launchFullscreen);

    m_autoZoom = new QComboBox;
    m_autoZoom->addItems({ tr("Off"), tr("50%"), tr("100%"), tr("200%"), tr("Auto Fit") });
    m_autoZoom->setCurrentIndex(qBound(0, m_settings.autoZoom, 4));

    form->addRow(m_rememberPosition);
    form->addRow(m_keepHistory);
    form->addRow(m_showOsd);
    form->addRow(m_launchFullscreen);
    form->addRow(tr("Auto-zoom:"), m_autoZoom);

    m_language = new QComboBox;
    m_language->addItem(tr("System default"), QString());
    m_language->addItem(QStringLiteral("English"), QStringLiteral("en"));
    for (const QString& code : PoTranslator::availableLanguages()) {
        if (code != QLatin1String("en_GB")) {
            m_language->addItem(PoTranslator::languageName(code), code);
        }
    }
    m_language->setCurrentIndex(qMax(0, m_language->findData(m_settings.language)));
    form->addRow(tr("Language:"), m_language);
    form->addRow(new QLabel(tr("The language changes after the player is restarted.")));
    return page;
}

QWidget* OptionsDialog::createPlaybackPage()
{
    auto* page = new QWidget;
    auto* form = new QFormLayout(page);

    m_hwDecoding = new QCheckBox(tr("Use hardware video decoding when available"));
    m_hwDecoding->setChecked(m_settings.hwDecoding);

    m_audioLanguages = new QLineEdit(m_settings.audioLanguages);
    m_audioLanguages->setPlaceholderText(tr("e.g. eng jpn"));

    m_volumeStep = new QSpinBox;
    m_volumeStep->setRange(1, 25);
    m_volumeStep->setSuffix(tr(" %"));
    m_volumeStep->setValue(m_settings.volumeStep);

    auto makeSeekBox = [this](int value) {
        auto* box = new QSpinBox(this);
        box->setRange(100, 600000);
        box->setSingleStep(500);
        box->setSuffix(tr(" ms"));
        box->setValue(value);
        return box;
    };
    m_seekSmall = makeSeekBox(m_settings.seekSmallMs);
    m_seekMedium = makeSeekBox(m_settings.seekMediumMs);
    m_seekLarge = makeSeekBox(m_settings.seekLargeMs);

    m_speedStep = new QSpinBox;
    m_speedStep->setRange(0, 100);
    m_speedStep->setSingleStep(5);
    m_speedStep->setSuffix(tr(" %"));
    m_speedStep->setSpecialValueText(tr("Auto (x2)"));
    m_speedStep->setValue(m_settings.speedStep);

    form->addRow(m_hwDecoding);
    form->addRow(tr("Preferred audio languages:"), m_audioLanguages);
    form->addRow(tr("Volume step:"), m_volumeStep);
    form->addRow(tr("Small jump:"), m_seekSmall);
    form->addRow(tr("Medium jump:"), m_seekMedium);
    form->addRow(tr("Large jump:"), m_seekLarge);
    form->addRow(tr("Speed step:"), m_speedStep);
    return page;
}

QWidget* OptionsDialog::createAudioPage()
{
    auto* page = new QWidget;
    auto* form = new QFormLayout(page);

    m_multichannel = new QCheckBox(tr("Use the speaker layout of the output device (5.1 / 7.1)"));
    m_multichannel->setChecked(m_settings.multichannel);
    m_normalize = new QCheckBox(tr("Normalize"));
    m_normalize->setChecked(m_settings.normalize);
    m_boost = new QSpinBox;
    m_boost->setRange(100, 300);
    m_boost->setSingleStep(10);
    m_boost->setSuffix(tr(" %"));
    m_boost->setValue(m_settings.boost);

    form->addRow(m_multichannel);
    form->addRow(new QLabel(tr("Without this option the sound is downmixed to stereo.")));
    form->addRow(m_normalize);
    form->addRow(tr("Boost:"), m_boost);

    // Custom downmix: which input channels go to which speaker
    m_channelMapping = new QCheckBox(tr("Enable custom channel mapping"));
    m_channelMapping->setChecked(m_settings.channelMapping);
    auto* matrix = new QWidget;
    auto* grid = new QGridLayout(matrix);
    grid->setContentsMargins(20, 0, 0, 0);
    grid->addWidget(new QLabel(tr("input channels:")), 0, 0);
    grid->addWidget(new QLabel(tr("Left")), 1, 0);
    grid->addWidget(new QLabel(tr("Right")), 2, 0);
    static const char* const channels[8] = { "FL", "FR", "FC", "LFE", "BL", "BR", "SL", "SR" };
    for (int column = 0; column < 8; column++) {
        const QString name = QString::fromLatin1(channels[column]);
        grid->addWidget(new QLabel(name), 0, column + 1, Qt::AlignHCenter);
        for (int row = 0; row < 2; row++) {
            auto* box = new QCheckBox;
            box->setChecked((row == 0 ? m_settings.mappingLeft : m_settings.mappingRight).contains(name));
            box->setAccessibleName(QStringLiteral("%1 > %2").arg(name, row == 0 ? QStringLiteral("L") : QStringLiteral("R")));
            box->setProperty("channel", name);
            m_mapping[row][column] = box;
            grid->addWidget(box, row + 1, column + 1, Qt::AlignHCenter);
        }
    }
    matrix->setEnabled(m_settings.channelMapping);
    connect(m_channelMapping, &QCheckBox::toggled, matrix, &QWidget::setEnabled);
    form->addRow(m_channelMapping);
    form->addRow(matrix);
    form->addRow(new QLabel(tr("The mapping replaces the standard downmix while the sound is played in stereo.")));

    QLabel* status = nullptr;
    m_audioFilters = createFilterEdit(m_settings.audioFilters, false, status);
    form->addRow(tr("Filters:"), m_audioFilters);
    form->addRow(QString(), status);
    return page;
}

QWidget* OptionsDialog::createVideoPage()
{
    auto* page = new QWidget;
    auto* form = new QFormLayout(page);

    m_deinterlace = new QComboBox;
    m_deinterlace->addItems({ tr("Off"), tr("Auto"), tr("Always") });
    m_deinterlace->setCurrentIndex(qBound(0, m_settings.deinterlace, 2));
    m_resizer = new QComboBox;
    m_resizer->addItems({ tr("Bilinear"), tr("Bicubic"), QStringLiteral("FSR 1.0 (EASU)") });
    m_resizer->setCurrentIndex(qBound(0, m_settings.resizer, 2));
    m_outputRange = new QComboBox;
    m_outputRange->addItems({ QStringLiteral("0 - 255"), QStringLiteral("16 - 235") });
    m_outputRange->setCurrentIndex(m_settings.limitedOutput ? 1 : 0);

    const auto makeSlider = [this](int minimum, int maximum, int value) {
        auto* slider = new QSlider(Qt::Horizontal, this);
        slider->setRange(minimum, maximum);
        slider->setValue(value);
        return slider;
    };
    m_brightness = makeSlider(-100, 100, m_settings.brightness);
    m_contrast = makeSlider(-100, 100, m_settings.contrast);
    m_hue = makeSlider(-180, 180, m_settings.hue);
    m_saturation = makeSlider(-100, 100, m_settings.saturation);
    auto* reset = new QPushButton(tr("Reset"));
    connect(reset, &QPushButton::clicked, this, [this] {
        for (QSlider* slider : { m_brightness, m_contrast, m_hue, m_saturation }) {
            slider->setValue(0);
        }
    });

    form->addRow(tr("Deinterlacing:"), m_deinterlace);
    form->addRow(tr("Resizer:"), m_resizer);
    form->addRow(tr("Output Range:"), m_outputRange);
    form->addRow(tr("Brightness"), m_brightness);
    form->addRow(tr("Contrast"), m_contrast);
    form->addRow(tr("Hue"), m_hue);
    form->addRow(tr("Saturation"), m_saturation);
    form->addRow(QString(), reset);

    QLabel* status = nullptr;
    m_videoFilters = createFilterEdit(m_settings.videoFilters, true, status);
    form->addRow(tr("Filters:"), m_videoFilters);
    form->addRow(QString(), status);
    return page;
}

// Line edit for an FFmpeg filter chain; the chain is checked while typing.
QLineEdit* OptionsDialog::createFilterEdit(const QString& chain, bool video, QLabel*& status)
{
    auto* edit = new QLineEdit(chain);
    edit->setPlaceholderText(video ? QStringLiteral("hqdn3d,unsharp=5:5:0.8") : QStringLiteral("equalizer=f=100:t=q:w=1:g=4"));
    edit->setClearButtonEnabled(true);
    edit->setMinimumWidth(380);
    status = new QLabel;
    status->setWordWrap(true);
    QLabel* label = status;
    const auto check = [edit, label, video] {
        const QString text = edit->text().trimmed();
        if (text.isEmpty()) {
            label->setText(video ? tr("FFmpeg video filter chain (libavfilter syntax), applied to the decoded frames. Empty: none.")
                           : tr("FFmpeg audio filter chain (libavfilter syntax), applied before normalization and boost. Empty: none."));
            return;
        }
        const QString error = PlayerCore::checkFilters(text, video);
        label->setText(error.isEmpty() ? tr("The filter chain is valid.") : tr("Error: %1").arg(error));
    };
    connect(edit, &QLineEdit::editingFinished, this, check);
    check();
    return edit;
}

QWidget* OptionsDialog::createWebPage()
{
    auto* page = new QWidget;
    auto* form = new QFormLayout(page);

    m_webEnabled = new QCheckBox(tr("Listen on port:"));
    m_webEnabled->setChecked(m_settings.webEnabled);
    m_webPort = new QSpinBox;
    m_webPort->setRange(1024, 65535);
    m_webPort->setValue(m_settings.webPort);
    m_webLocalOnly = new QCheckBox(tr("Allow access from localhost only"));
    m_webLocalOnly->setChecked(m_settings.webLocalOnly);

    form->addRow(m_webEnabled, m_webPort);
    form->addRow(m_webLocalOnly);
    auto* hint = new QLabel(tr("The player can then be controlled from a browser at http://localhost:PORT/. "
                               "Anyone who can reach the port can control playback, so only allow other "
                               "computers on a network you trust."));
    hint->setWordWrap(true);
    form->addRow(hint);
    return page;
}

QWidget* OptionsDialog::createSubtitlesPage()
{
    auto* page = new QWidget;
    auto* form = new QFormLayout(page);

    m_autoloadSubtitles = new QCheckBox(tr("Auto-load subtitle files next to the video"));
    m_autoloadSubtitles->setChecked(m_settings.autoloadSubtitles);

    m_subtitleLanguages = new QLineEdit(m_settings.subtitleLanguages);
    m_subtitleLanguages->setPlaceholderText(tr("e.g. eng rus"));

    m_subtitleEncoding = new QComboBox;
    m_subtitleEncoding->setEditable(true);
    m_subtitleEncoding->addItems({
        QStringLiteral("CP1250"), QStringLiteral("CP1251"), QStringLiteral("CP1252"), QStringLiteral("CP1253"),
        QStringLiteral("CP1254"), QStringLiteral("CP1255"), QStringLiteral("CP1256"), QStringLiteral("CP1257"),
        QStringLiteral("CP932"), QStringLiteral("CP949"), QStringLiteral("GB18030"), QStringLiteral("BIG5"),
        QStringLiteral("KOI8-R"), QStringLiteral("ISO-8859-1"), QStringLiteral("ISO-8859-2")
    });
    m_subtitleEncoding->setCurrentText(m_settings.subtitleEncoding);

    m_subtitleScale = new QSpinBox;
    m_subtitleScale->setRange(25, 400);
    m_subtitleScale->setSingleStep(5);
    m_subtitleScale->setSuffix(tr(" %"));
    m_subtitleScale->setValue(m_settings.subtitleScale);

    m_subtitlePosition = new QSpinBox;
    m_subtitlePosition->setRange(0, 100);
    m_subtitlePosition->setSuffix(tr(" %"));
    m_subtitlePosition->setValue(m_settings.subtitlePosition);

    form->addRow(m_autoloadSubtitles);
    form->addRow(tr("Preferred subtitle languages:"), m_subtitleLanguages);
    form->addRow(tr("Encoding of non-Unicode files:"), m_subtitleEncoding);
    form->addRow(tr("Text size:"), m_subtitleScale);
    form->addRow(tr("Vertical position:"), m_subtitlePosition);
    m_subtitleApiKey = new QLineEdit(m_settings.subtitleApiKey);
    m_subtitleApiKey->setMinimumWidth(300);
    form->addRow(tr("OpenSubtitles.com API key:"), m_subtitleApiKey);

    // Default style for formats without styling (SRT, WebVTT, ...)
    m_customStyle = new QCheckBox(tr("Use this style for plain text subtitles (applies to newly opened files):"));
    m_customStyle->setChecked(m_settings.subtitleCustomStyle);
    m_subtitleFont = new QFontComboBox;
    m_subtitleFont->setCurrentFont(QFont(m_settings.subtitleFont));
    m_subtitleFontSize = new QSpinBox;
    m_subtitleFontSize->setRange(6, 72);
    m_subtitleFontSize->setValue(m_settings.subtitleFontSize);
    m_subtitleBold = new QCheckBox(tr("Bold"));
    m_subtitleBold->setChecked(m_settings.subtitleBold);
    const auto makeColorButton = [this](const QString& color) {
        auto* button = new QPushButton(this);
        button->setProperty("color", color);
        button->setText(color);
        connect(button, &QPushButton::clicked, this, [this, button] {
            const QColor chosen = QColorDialog::getColor(QColor(button->property("color").toString()), this);
            if (chosen.isValid()) {
                button->setProperty("color", chosen.name());
                button->setText(chosen.name());
            }
        });
        return button;
    };
    m_subtitleColor = makeColorButton(m_settings.subtitleColor);
    m_subtitleOutlineColor = makeColorButton(m_settings.subtitleOutlineColor);
    m_subtitleOutline = new QSpinBox;
    m_subtitleOutline->setRange(0, 60);
    m_subtitleOutline->setValue(m_settings.subtitleOutline);
    m_subtitleShadow = new QSpinBox;
    m_subtitleShadow->setRange(0, 60);
    m_subtitleShadow->setValue(m_settings.subtitleShadow);

    form->addRow(m_customStyle);
    form->addRow(tr("Font:"), m_subtitleFont);
    form->addRow(tr("Size:"), m_subtitleFontSize);
    form->addRow(m_subtitleBold);
    form->addRow(tr("Text color:"), m_subtitleColor);
    form->addRow(tr("Outline color:"), m_subtitleOutlineColor);
    form->addRow(tr("Outline width (x0.1):"), m_subtitleOutline);
    form->addRow(tr("Shadow depth (x0.1):"), m_subtitleShadow);
    return page;
}

QWidget* OptionsDialog::createKeysPage()
{
    auto* page = new QWidget;
    auto* layout = new QVBoxLayout(page);

    m_keys = new QTableWidget(int(m_shortcuts.size()), 2, page);
    m_keys->setHorizontalHeaderLabels({ tr("Command"), tr("Key") });
    m_keys->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_keys->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Fixed);
    m_keys->setColumnWidth(1, 180);
    m_keys->verticalHeader()->hide();
    m_keys->setSelectionMode(QAbstractItemView::NoSelection);

    for (int row = 0; row < m_shortcuts.size(); row++) {
        auto* item = new QTableWidgetItem(m_shortcuts[row].text);
        item->setFlags(Qt::ItemIsEnabled);
        m_keys->setItem(row, 0, item);
        auto* edit = new QKeySequenceEdit(m_shortcuts[row].current, m_keys);
        edit->setClearButtonEnabled(true);
        m_keys->setCellWidget(row, 1, edit);
    }

    auto* reset = new QPushButton(tr("Reset All to Defaults"), page);
    connect(reset, &QPushButton::clicked, this, [this] {
        for (int row = 0; row < m_shortcuts.size(); row++) {
            if (auto* edit = qobject_cast<QKeySequenceEdit*>(m_keys->cellWidget(row, 1))) {
                edit->setKeySequence(m_shortcuts[row].defaultKey);
            }
        }
    });

    layout->addWidget(m_keys);
    layout->addWidget(reset, 0, Qt::AlignLeft);
    return page;
}

Settings OptionsDialog::settings() const
{
    Settings s = m_settings;
    s.rememberPosition = m_rememberPosition->isChecked();
    s.keepHistory = m_keepHistory->isChecked();
    s.showOsd = m_showOsd->isChecked();
    s.launchFullscreen = m_launchFullscreen->isChecked();
    s.autoZoom = m_autoZoom->currentIndex();

    s.hwDecoding = m_hwDecoding->isChecked();
    s.audioLanguages = m_audioLanguages->text().trimmed();
    s.volumeStep = m_volumeStep->value();
    s.seekSmallMs = m_seekSmall->value();
    s.seekMediumMs = m_seekMedium->value();
    s.seekLargeMs = m_seekLarge->value();
    s.speedStep = m_speedStep->value();

    s.autoloadSubtitles = m_autoloadSubtitles->isChecked();
    s.subtitleLanguages = m_subtitleLanguages->text().trimmed();
    s.subtitleEncoding = m_subtitleEncoding->currentText().trimmed();
    s.subtitleScale = m_subtitleScale->value();
    s.subtitlePosition = m_subtitlePosition->value();
    s.subtitleCustomStyle = m_customStyle->isChecked();
    s.subtitleFont = m_subtitleFont->currentFont().family();
    s.subtitleFontSize = m_subtitleFontSize->value();
    s.subtitleBold = m_subtitleBold->isChecked();
    s.subtitleColor = m_subtitleColor->property("color").toString();
    s.subtitleOutlineColor = m_subtitleOutlineColor->property("color").toString();
    s.subtitleOutline = m_subtitleOutline->value();
    s.subtitleShadow = m_subtitleShadow->value();

    s.language = m_language->currentData().toString();
    s.multichannel = m_multichannel->isChecked();
    s.channelMapping = m_channelMapping->isChecked();
    s.mappingLeft.clear();
    s.mappingRight.clear();
    for (int column = 0; column < 8; column++) {
        if (m_mapping[0][column]->isChecked()) {
            s.mappingLeft << m_mapping[0][column]->property("channel").toString();
        }
        if (m_mapping[1][column]->isChecked()) {
            s.mappingRight << m_mapping[1][column]->property("channel").toString();
        }
    }
    s.subtitleApiKey = m_subtitleApiKey->text().trimmed();
    s.normalize = m_normalize->isChecked();
    s.boost = m_boost->value();
    s.deinterlace = m_deinterlace->currentIndex();
    s.resizer = m_resizer->currentIndex();
    s.limitedOutput = m_outputRange->currentIndex() == 1;
    s.brightness = m_brightness->value();
    s.contrast = m_contrast->value();
    s.hue = m_hue->value();
    s.saturation = m_saturation->value();
    s.videoFilters = m_videoFilters->text().trimmed();
    s.audioFilters = m_audioFilters->text().trimmed();
    s.webEnabled = m_webEnabled->isChecked();
    s.webPort = m_webPort->value();
    s.webLocalOnly = m_webLocalOnly->isChecked();
    return s;
}

QList<ShortcutEntry> OptionsDialog::shortcuts() const
{
    QList<ShortcutEntry> result = m_shortcuts;
    for (int row = 0; row < result.size(); row++) {
        if (auto* edit = qobject_cast<QKeySequenceEdit*>(m_keys->cellWidget(row, 1))) {
            result[row].current = edit->keySequence();
        }
    }
    return result;
}
