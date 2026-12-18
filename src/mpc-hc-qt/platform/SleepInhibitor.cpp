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

#include "SleepInhibitor.h"

#if defined(Q_OS_MACOS)
#include <IOKit/pwr_mgt/IOPMLib.h>
#elif defined(MPC_HAVE_DBUS)
#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusReply>
#endif

SleepInhibitor::~SleepInhibitor()
{
    setActive(false);
}

void SleepInhibitor::setActive(bool active)
{
    if (active == m_active) {
        return;
    }

#if defined(Q_OS_MACOS)
    if (active) {
        IOPMAssertionID id = 0;
        if (IOPMAssertionCreateWithName(kIOPMAssertionTypePreventUserIdleDisplaySleep, kIOPMAssertionLevelOn,
                                        CFSTR("MPC-HC video playback"), &id) != kIOReturnSuccess) {
            return;
        }
        m_cookie = id;
    } else {
        IOPMAssertionRelease(IOPMAssertionID(m_cookie));
        m_cookie = 0;
    }
#elif defined(MPC_HAVE_DBUS)
    QDBusInterface screenSaver(QStringLiteral("org.freedesktop.ScreenSaver"), QStringLiteral("/org/freedesktop/ScreenSaver"),
                               QStringLiteral("org.freedesktop.ScreenSaver"), QDBusConnection::sessionBus());
    if (!screenSaver.isValid()) {
        return;
    }
    if (active) {
        const QDBusReply<quint32> reply = screenSaver.call(QStringLiteral("Inhibit"), QStringLiteral("mpc-hc"),
                                                           QStringLiteral("Video playback"));
        if (!reply.isValid()) {
            return;
        }
        m_cookie = reply.value();
    } else {
        screenSaver.call(QStringLiteral("UnInhibit"), m_cookie);
        m_cookie = 0;
    }
#endif

    m_active = active;
}
