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

#include "PowerActions.h"

#include <QProcess>
#include <QStringList>

bool PowerActions::perform(Action action)
{
    QString program;
    QStringList arguments;

#if defined(Q_OS_MACOS)
    const auto systemEvents = [&](const char* verb) {
        program = QStringLiteral("/usr/bin/osascript");
        arguments = { QStringLiteral("-e"), QStringLiteral("tell application \"System Events\" to %1").arg(QString::fromLatin1(verb)) };
    };
    switch (action) {
        case MonitorOff:
        case Lock: // the display locks if a password is required after sleep
            program = QStringLiteral("/usr/bin/pmset");
            arguments = { QStringLiteral("displaysleepnow") };
            break;
        case Standby:
        case Hibernate:
            program = QStringLiteral("/usr/bin/pmset");
            arguments = { QStringLiteral("sleepnow") };
            break;
        case Shutdown:
            systemEvents("shut down");
            break;
        case LogOff:
            systemEvents("log out");
            break;
    }
#else
    switch (action) {
        case MonitorOff:
            program = QStringLiteral("xset");
            arguments = { QStringLiteral("dpms"), QStringLiteral("force"), QStringLiteral("off") };
            break;
        case Standby:
            program = QStringLiteral("systemctl");
            arguments = { QStringLiteral("suspend") };
            break;
        case Hibernate:
            program = QStringLiteral("systemctl");
            arguments = { QStringLiteral("hibernate") };
            break;
        case Shutdown:
            program = QStringLiteral("systemctl");
            arguments = { QStringLiteral("poweroff") };
            break;
        case LogOff:
            program = QStringLiteral("loginctl");
            arguments = { QStringLiteral("terminate-session"), qEnvironmentVariable("XDG_SESSION_ID") };
            break;
        case Lock:
            program = QStringLiteral("loginctl");
            arguments = { QStringLiteral("lock-session") };
            break;
    }
#endif

    return QProcess::startDetached(program, arguments);
}
