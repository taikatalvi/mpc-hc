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

#include "ui/MainWindow.h"
#include "ui/PoTranslator.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QFileOpenEvent>
#include <QIcon>
#include <QSettings>
#include <QSurfaceFormat>
#include <QTimer>

extern "C" {
#include <libavutil/log.h>
}

namespace
{
    // Receives "open document" requests from the desktop (Finder, Dock).
    class Application : public QApplication
    {
    public:
        using QApplication::QApplication;

        MainWindow* window = nullptr;
        QStringList pendingFiles;

    protected:
        bool event(QEvent* event) override {
            if (event->type() == QEvent::FileOpen) {
                const auto* openEvent = static_cast<QFileOpenEvent*>(event);
                const QString file = openEvent->file().isEmpty() ? openEvent->url().toString() : openEvent->file();
                if (window) {
                    window->openFiles({ file });
                } else {
                    pendingFiles << file;
                }
                return true;
            }
            return QApplication::event(event);
        }
    };
}

int main(int argc, char* argv[])
{
    // The renderer needs an OpenGL 3.3 core profile context (or GLES 3).
    QSurfaceFormat format;
    format.setRenderableType(QSurfaceFormat::DefaultRenderableType);
    format.setVersion(3, 3);
    format.setProfile(QSurfaceFormat::CoreProfile);
    format.setSwapInterval(1);
    QSurfaceFormat::setDefaultFormat(format);

    QCoreApplication::setOrganizationName(QStringLiteral("MPC-HC"));
    QCoreApplication::setOrganizationDomain(QStringLiteral("mpc-hc.org"));
    QCoreApplication::setApplicationName(QStringLiteral("MPC-HC"));
    QCoreApplication::setApplicationVersion(QStringLiteral(MPC_VERSION_STRING));

    Application app(argc, argv);
    QGuiApplication::setApplicationDisplayName(QStringLiteral("MPC-HC"));
    QGuiApplication::setDesktopFileName(QStringLiteral("mpc-hc"));
#ifndef Q_OS_MACOS
    QApplication::setWindowIcon(QIcon(QStringLiteral(":/res/mpc-hc.png")));
#endif

    av_log_set_level(AV_LOG_ERROR);

    // Interface language: the configured one, otherwise that of the system.
    PoTranslator translator;
    {
        QString language = QSettings().value("player/language").toString();
        if (language.isEmpty()) {
            language = PoTranslator::systemLanguage();
        }
        if (translator.load(language)) {
            QCoreApplication::installTranslator(&translator);
        }
    }

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Media Player Classic - Home Cinema"));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument(QStringLiteral("files"), QStringLiteral("Files, directories or URLs to play."),
                                 QStringLiteral("[files...]"));
    const QCommandLineOption fullscreenOption(QStringLiteral("fullscreen"), QStringLiteral("Start in full-screen mode."));
    const QCommandLineOption startOption(QStringLiteral("start"), QStringLiteral("Start playing at <ms> milliseconds."),
                                         QStringLiteral("ms"));
    const QCommandLineOption volumeOption(QStringLiteral("volume"), QStringLiteral("Set the volume (0-100)."),
                                          QStringLiteral("percent"));
    const QCommandLineOption closeOption(QStringLiteral("close"), QStringLiteral("Close the player after playback."));
    const QCommandLineOption muteOption(QStringLiteral("mute"), QStringLiteral("Start with the audio muted."));
    parser.addOptions({ fullscreenOption, startOption, volumeOption, closeOption, muteOption });
    parser.process(app);

    MainWindow window;
    window.setCommandLineHelp(parser.helpText());

    MainWindow::StartOptions options;
    options.fullscreen = parser.isSet(fullscreenOption);
    options.closeAfterPlayback = parser.isSet(closeOption);
    options.startPosition = parser.value(startOption).toDouble() / 1000.0;
    if (parser.isSet(volumeOption)) {
        options.volume = qBound(0, parser.value(volumeOption).toInt(), 100);
    }
    options.mute = parser.isSet(muteOption);
    window.setStartOptions(options);
    window.show();

    app.window = &window;
    const QStringList files = parser.positionalArguments() + app.pendingFiles;
    if (!files.isEmpty()) {
        // Open once the event loop runs, so that the window is on screen.
        QTimer::singleShot(0, &window, [&window, files] { window.openFiles(files); });
    }

    return app.exec();
}
