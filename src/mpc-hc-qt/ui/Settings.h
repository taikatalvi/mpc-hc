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
#include <QLocale>
#include <QSettings>
#include <QString>
#include <QStringList>
#include <QVariantMap>

// Persistent player options (stored with QSettings).
struct Settings {
    enum AutoZoom { ZoomOff, Zoom50, Zoom100, Zoom200, ZoomAutoFit };
    // The values after Exit are one-shot system actions and never stored.
    enum AfterPlayback { DoNothing, PlayNextInFolder, Exit, MonitorOff, Standby, Hibernate, Shutdown, LogOff, Lock };
    enum Repeat { RepeatOff, RepeatFile, RepeatPlaylist };

    // Player
    bool rememberPosition = false;
    bool keepHistory = true;
    bool showOsd = true;
    bool launchFullscreen = false;
    int autoZoom = Zoom100;
    QString language; // empty: follow the system, "en": untranslated

    // Playback
    bool hwDecoding = true;
    int volume = 100;
    bool muted = false;
    int volumeStep = 5;
    int seekSmallMs = 1000;
    int seekMediumMs = 5000;
    int seekLargeMs = 20000;
    int speedStep = 0; // percent; 0 doubles / halves the rate like the original
    QString audioLanguages;
    int repeat = RepeatOff;
    int afterPlayback = DoNothing;

    // Audio
    bool multichannel = false;
    // Custom downmix to stereo: input channels mixed into each speaker
    bool channelMapping = false;
    QStringList mappingLeft { QStringLiteral("FL"), QStringLiteral("FC"), QStringLiteral("LFE"), QStringLiteral("BL"), QStringLiteral("SL") };
    QStringList mappingRight { QStringLiteral("FR"), QStringLiteral("FC"), QStringLiteral("LFE"), QStringLiteral("BR"), QStringLiteral("SR") };
    bool normalize = false;
    int boost = 100; // percent

    // Video
    int deinterlace = 1; // 0: off, 1: auto, 2: always
    int resizer = 1;     // 0: bilinear, 1: bicubic, 2: FSR 1.0 (EASU)

    // Enhancement: one switch for a set of picture improvements
    bool enhance = false;
    bool enhanceUpscale = true; // edge adaptive upscaling
    int enhanceSharpen = 2;     // 0: off, 1: low, 2: medium, 3: high
    int enhanceDenoise = 0;     // 0: off, 1: low, 2: medium, 3: high
    int enhanceMotion = 0;      // 0: off, 1: frame blending, 2: motion compensation
    bool enhanceNeural = true;  // use the neural processors of macOS where possible
    bool limitedOutput = false;
    int brightness = 0;
    int contrast = 0;
    int hue = 0;
    int saturation = 0;
    QString videoFilters; // libavfilter chain, empty: none
    QString audioFilters;

    // Pixel shaders (names without the ".glsl" extension)
    QStringList shadersPre;
    QStringList shadersPost;
    bool shadersPreEnabled = true;
    bool shadersPostEnabled = true;
    QVariantMap shaderPresets; // name -> { "pre": list, "post": list }
    QString shaderPreset;

    // Subtitles
    bool subtitlesEnabled = true;
    bool autoloadSubtitles = true;
    QString subtitleLanguages;
    QString subtitleEncoding;
    int subtitleScale = 100;
    int subtitlePosition = 100;
    bool subtitleCustomStyle = false;
    QString subtitleFont = QStringLiteral("Arial");
    int subtitleFontSize = 18;
    bool subtitleBold = false;
    QString subtitleColor = QStringLiteral("#ffffff");
    QString subtitleOutlineColor = QStringLiteral("#000000");
    int subtitleOutline = 15; // tenths of a pixel at 288 lines
    int subtitleShadow = 10;
    QString subtitleApiKey; // OpenSubtitles.com

    // Web interface
    bool webEnabled = false;
    int webPort = 13579;
    bool webLocalOnly = true;

    // View
    bool showSeekBar = true;
    bool showControls = true;
    bool showStatistics = false;
    bool showInformation = false;
    bool showSubresync = false;
    bool showEdl = false;
    bool showStatus = true;
    bool showPlaylist = false;
    bool alwaysOnTop = false;
    int frameMode = 4; // VideoWidget::FromInside

    QStringList recentFiles;
    QStringList favorites; // "position;url"
    QVariantMap positions; // url -> seconds
    QVariantMap shortcuts; // action id -> key sequence

    static QString defaultSubtitleEncoding() {
        // Most likely legacy code page for subtitle files that are not UTF-8.
        switch (QLocale::system().language()) {
            case QLocale::Russian:
            case QLocale::Ukrainian:
            case QLocale::Belarusian:
            case QLocale::Bulgarian:
            case QLocale::Serbian:
            case QLocale::Macedonian:
                return QStringLiteral("CP1251");
            case QLocale::Polish:
            case QLocale::Czech:
            case QLocale::Slovak:
            case QLocale::Hungarian:
            case QLocale::Romanian:
            case QLocale::Croatian:
            case QLocale::Slovenian:
                return QStringLiteral("CP1250");
            case QLocale::Greek:
                return QStringLiteral("CP1253");
            case QLocale::Turkish:
                return QStringLiteral("CP1254");
            case QLocale::Hebrew:
                return QStringLiteral("CP1255");
            case QLocale::Arabic:
                return QStringLiteral("CP1256");
            case QLocale::Japanese:
                return QStringLiteral("CP932");
            case QLocale::Korean:
                return QStringLiteral("CP949");
            case QLocale::Chinese:
                return QStringLiteral("GB18030");
            default:
                return QStringLiteral("CP1252");
        }
    }

    // ASS header with the "Default" style for subtitles without own styling.
    QByteArray subtitleStyleHeader() const {
        if (!subtitleCustomStyle) {
            return QByteArray();
        }
        const auto assColor = [](const QString& html) {
            // "#rrggbb" -> "&H00BBGGRR"
            const QString hex = html.mid(1).rightJustified(6, QLatin1Char('0'));
            return QStringLiteral("&H00%1%2%3").arg(hex.mid(4, 2), hex.mid(2, 2), hex.mid(0, 2)).toUpper();
        };
        QString header = QStringLiteral(
                             "[Script Info]\nScriptType: v4.00+\nPlayResX: 384\nPlayResY: 288\nScaledBorderAndShadow: yes\n\n"
                             "[V4+ Styles]\n"
                             "Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, "
                             "Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, "
                             "Alignment, MarginL, MarginR, MarginV, Encoding\n"
                             "Style: Default,%1,%2,%3,&H000000FF,%4,&H80000000,%5,0,0,0,100,100,0,0,1,%6,%7,2,10,10,10,1\n\n"
                             "[Events]\nFormat: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n")
                         .arg(subtitleFont.isEmpty() ? QStringLiteral("Arial") : subtitleFont)
                         .arg(subtitleFontSize)
                         .arg(assColor(subtitleColor), assColor(subtitleOutlineColor))
                         .arg(subtitleBold ? -1 : 0)
                         .arg(subtitleOutline / 10.0, 0, 'f', 1)
                         .arg(subtitleShadow / 10.0, 0, 'f', 1);
        return header.toUtf8();
    }

    static QStringList splitLanguages(const QString& text) {
        QString normalized = text;
        normalized.replace(QLatin1Char(','), QLatin1Char(' ')).replace(QLatin1Char(';'), QLatin1Char(' '));
        return normalized.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    }

    void load() {
        QSettings s;
        rememberPosition = s.value("player/rememberPosition", rememberPosition).toBool();
        keepHistory = s.value("player/keepHistory", keepHistory).toBool();
        showOsd = s.value("player/showOsd", showOsd).toBool();
        launchFullscreen = s.value("player/launchFullscreen", launchFullscreen).toBool();
        autoZoom = s.value("player/autoZoom", autoZoom).toInt();

        hwDecoding = s.value("playback/hwDecoding", hwDecoding).toBool();
        volume = s.value("playback/volume", volume).toInt();
        muted = s.value("playback/muted", muted).toBool();
        volumeStep = s.value("playback/volumeStep", volumeStep).toInt();
        seekSmallMs = s.value("playback/seekSmallMs", seekSmallMs).toInt();
        seekMediumMs = s.value("playback/seekMediumMs", seekMediumMs).toInt();
        seekLargeMs = s.value("playback/seekLargeMs", seekLargeMs).toInt();
        speedStep = s.value("playback/speedStep", speedStep).toInt();
        audioLanguages = s.value("playback/audioLanguages", audioLanguages).toString();
        repeat = s.value("playback/repeat", repeat).toInt();
        afterPlayback = s.value("playback/afterPlayback", afterPlayback).toInt();

        subtitlesEnabled = s.value("subtitles/enabled", subtitlesEnabled).toBool();
        autoloadSubtitles = s.value("subtitles/autoload", autoloadSubtitles).toBool();
        subtitleLanguages = s.value("subtitles/languages", subtitleLanguages).toString();
        subtitleEncoding = s.value("subtitles/encoding", defaultSubtitleEncoding()).toString();
        subtitleScale = s.value("subtitles/scale", subtitleScale).toInt();
        subtitlePosition = s.value("subtitles/position", subtitlePosition).toInt();

        showSeekBar = s.value("view/seekBar", showSeekBar).toBool();
        showControls = s.value("view/controls", showControls).toBool();
        showStatistics = s.value("view/statistics", showStatistics).toBool();
        showStatus = s.value("view/status", showStatus).toBool();
        showPlaylist = s.value("view/playlist", showPlaylist).toBool();
        alwaysOnTop = s.value("view/alwaysOnTop", alwaysOnTop).toBool();
        frameMode = s.value("view/frameMode", frameMode).toInt();

        language = s.value("player/language", language).toString();
        multichannel = s.value("audio/multichannel", multichannel).toBool();
        channelMapping = s.value("audio/channelMapping", channelMapping).toBool();
        mappingLeft = s.value("audio/mappingLeft", mappingLeft).toStringList();
        mappingRight = s.value("audio/mappingRight", mappingRight).toStringList();
        subtitleApiKey = s.value("subtitles/apiKey").toString();
        showEdl = s.value("view/edl", showEdl).toBool();
        normalize = s.value("audio/normalize", normalize).toBool();
        boost = s.value("audio/boost", boost).toInt();
        deinterlace = s.value("video/deinterlace", deinterlace).toInt();
        resizer = s.value("video/resizer", resizer).toInt();
        enhance = s.value("enhancement/enabled", enhance).toBool();
        enhanceUpscale = s.value("enhancement/upscale", enhanceUpscale).toBool();
        enhanceSharpen = s.value("enhancement/sharpen", enhanceSharpen).toInt();
        enhanceDenoise = s.value("enhancement/denoise", enhanceDenoise).toInt();
        enhanceMotion = s.value("enhancement/motion", enhanceMotion).toInt();
        enhanceNeural = s.value("enhancement/neural", enhanceNeural).toBool();
        limitedOutput = s.value("video/limitedOutput", limitedOutput).toBool();
        brightness = s.value("video/brightness", brightness).toInt();
        contrast = s.value("video/contrast", contrast).toInt();
        hue = s.value("video/hue", hue).toInt();
        saturation = s.value("video/saturation", saturation).toInt();
        videoFilters = s.value("video/filters", videoFilters).toString();
        audioFilters = s.value("audio/filters", audioFilters).toString();
        shadersPre = s.value("shaders/preResize").toStringList();
        shadersPost = s.value("shaders/postResize").toStringList();
        shadersPreEnabled = s.value("shaders/preResizeEnabled", shadersPreEnabled).toBool();
        shadersPostEnabled = s.value("shaders/postResizeEnabled", shadersPostEnabled).toBool();
        shaderPresets = s.value("shaders/presets").toMap();
        shaderPreset = s.value("shaders/preset").toString();
        subtitleCustomStyle = s.value("subtitles/customStyle", subtitleCustomStyle).toBool();
        subtitleFont = s.value("subtitles/font", subtitleFont).toString();
        subtitleFontSize = s.value("subtitles/fontSize", subtitleFontSize).toInt();
        subtitleBold = s.value("subtitles/bold", subtitleBold).toBool();
        subtitleColor = s.value("subtitles/color", subtitleColor).toString();
        subtitleOutlineColor = s.value("subtitles/outlineColor", subtitleOutlineColor).toString();
        subtitleOutline = s.value("subtitles/outline", subtitleOutline).toInt();
        subtitleShadow = s.value("subtitles/shadow", subtitleShadow).toInt();
        webEnabled = s.value("web/enabled", webEnabled).toBool();
        webPort = s.value("web/port", webPort).toInt();
        webLocalOnly = s.value("web/localOnly", webLocalOnly).toBool();
        showInformation = s.value("view/information", showInformation).toBool();
        showSubresync = s.value("view/subresync", showSubresync).toBool();
        if (afterPlayback > Exit) {
            afterPlayback = DoNothing;
        }

        recentFiles = s.value("history/recentFiles").toStringList();
        favorites = s.value("history/favorites").toStringList();
        positions = s.value("history/positions").toMap();
        shortcuts = s.value("keys/shortcuts").toMap();
    }

    void save() const {
        QSettings s;
        s.setValue("player/rememberPosition", rememberPosition);
        s.setValue("player/keepHistory", keepHistory);
        s.setValue("player/showOsd", showOsd);
        s.setValue("player/launchFullscreen", launchFullscreen);
        s.setValue("player/autoZoom", autoZoom);

        s.setValue("playback/hwDecoding", hwDecoding);
        s.setValue("playback/volume", volume);
        s.setValue("playback/muted", muted);
        s.setValue("playback/volumeStep", volumeStep);
        s.setValue("playback/seekSmallMs", seekSmallMs);
        s.setValue("playback/seekMediumMs", seekMediumMs);
        s.setValue("playback/seekLargeMs", seekLargeMs);
        s.setValue("playback/speedStep", speedStep);
        s.setValue("playback/audioLanguages", audioLanguages);
        s.setValue("playback/repeat", repeat);
        s.setValue("playback/afterPlayback", afterPlayback > Exit ? int(DoNothing) : afterPlayback);

        s.setValue("subtitles/enabled", subtitlesEnabled);
        s.setValue("subtitles/autoload", autoloadSubtitles);
        s.setValue("subtitles/languages", subtitleLanguages);
        s.setValue("subtitles/encoding", subtitleEncoding);
        s.setValue("subtitles/scale", subtitleScale);
        s.setValue("subtitles/position", subtitlePosition);

        s.setValue("view/seekBar", showSeekBar);
        s.setValue("view/controls", showControls);
        s.setValue("view/statistics", showStatistics);
        s.setValue("view/status", showStatus);
        s.setValue("view/playlist", showPlaylist);
        s.setValue("view/alwaysOnTop", alwaysOnTop);
        s.setValue("view/frameMode", frameMode);

        s.setValue("player/language", language);
        s.setValue("audio/multichannel", multichannel);
        s.setValue("audio/channelMapping", channelMapping);
        s.setValue("audio/mappingLeft", mappingLeft);
        s.setValue("audio/mappingRight", mappingRight);
        s.setValue("subtitles/apiKey", subtitleApiKey);
        s.setValue("view/edl", showEdl);
        s.setValue("audio/normalize", normalize);
        s.setValue("audio/boost", boost);
        s.setValue("video/deinterlace", deinterlace);
        s.setValue("video/resizer", resizer);
        s.setValue("enhancement/enabled", enhance);
        s.setValue("enhancement/upscale", enhanceUpscale);
        s.setValue("enhancement/sharpen", enhanceSharpen);
        s.setValue("enhancement/denoise", enhanceDenoise);
        s.setValue("enhancement/motion", enhanceMotion);
        s.setValue("enhancement/neural", enhanceNeural);
        s.setValue("video/limitedOutput", limitedOutput);
        s.setValue("video/brightness", brightness);
        s.setValue("video/contrast", contrast);
        s.setValue("video/hue", hue);
        s.setValue("video/saturation", saturation);
        s.setValue("video/filters", videoFilters);
        s.setValue("audio/filters", audioFilters);
        s.setValue("shaders/preResize", shadersPre);
        s.setValue("shaders/postResize", shadersPost);
        s.setValue("shaders/preResizeEnabled", shadersPreEnabled);
        s.setValue("shaders/postResizeEnabled", shadersPostEnabled);
        s.setValue("shaders/presets", shaderPresets);
        s.setValue("shaders/preset", shaderPreset);
        s.setValue("subtitles/customStyle", subtitleCustomStyle);
        s.setValue("subtitles/font", subtitleFont);
        s.setValue("subtitles/fontSize", subtitleFontSize);
        s.setValue("subtitles/bold", subtitleBold);
        s.setValue("subtitles/color", subtitleColor);
        s.setValue("subtitles/outlineColor", subtitleOutlineColor);
        s.setValue("subtitles/outline", subtitleOutline);
        s.setValue("subtitles/shadow", subtitleShadow);
        s.setValue("web/enabled", webEnabled);
        s.setValue("web/port", webPort);
        s.setValue("web/localOnly", webLocalOnly);
        s.setValue("view/information", showInformation);
        s.setValue("view/subresync", showSubresync);

        s.setValue("history/recentFiles", recentFiles);
        s.setValue("history/favorites", favorites);
        s.setValue("history/positions", positions);
        s.setValue("keys/shortcuts", shortcuts);
    }
};
