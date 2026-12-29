/*
    SPDX-FileCopyrightText: 2026 QuickBar contributors

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "custommenucapture.h"

#include <KLocalizedString>
#include <KService>

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QVariantMap>

namespace
{
constexpr auto kwinService = "org.kde.KWin";
constexpr auto kwinPath = "/KWin";
constexpr auto kwinInterface = "org.kde.KWin";
constexpr auto queryWindowInfo = "queryWindowInfo";
constexpr auto userCancelError = "org.kde.KWin.Error.UserCancel";

QString resolveAppName(const QVariantMap &info, const QString &wmClass)
{
    QString name;
    const QString desktopFile = info.value(QStringLiteral("desktopFile")).toString();
    if (!desktopFile.isEmpty()) {
        QString desktopName = desktopFile;
        if (desktopName.endsWith(QLatin1String(".desktop"))) {
            desktopName.chop(8);
        }
        if (KService::Ptr service = KService::serviceByDesktopName(desktopName)) {
            name = service->name();
        } else if (KService::Ptr service = KService::serviceByStorageId(desktopFile)) {
            name = service->name();
        }
    }

    if (name.isEmpty()) {
        const QString segment = wmClass.section(QLatin1Char('.'), -1).trimmed();
        if (!segment.isEmpty() && !segment.at(0).isDigit()) {
            name = segment;
            name[0] = name[0].toUpper();
        }
    }
    if (name.isEmpty()) {
        name = info.value(QStringLiteral("caption")).toString().trimmed();
    }
    if (name.isEmpty()) {
        name = wmClass;
    }
    return name;
}
} // namespace

CustomMenuCapture::CustomMenuCapture(QObject *parent)
    : QObject(parent)
{
}

bool CustomMenuCapture::busy() const
{
    return m_busy;
}

void CustomMenuCapture::pickWindow()
{
    if (m_busy) {
        return;
    }

    const auto bus = QDBusConnection::sessionBus();
    if (!bus.isConnected() || !bus.interface()
        || !bus.interface()->isServiceRegistered(QLatin1String(kwinService))) {
        Q_EMIT failed(i18n("Could not read the selected window. Make sure KWin is running and try again."));
        return;
    }

    const QDBusMessage message = QDBusMessage::createMethodCall(QLatin1String(kwinService),
                                                                QLatin1String(kwinPath),
                                                                QLatin1String(kwinInterface),
                                                                QLatin1String(queryWindowInfo));

    m_busy = true;
    Q_EMIT busyChanged();

    auto *watcher = new QDBusPendingCallWatcher(bus.asyncCall(message), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *self) {
        self->deleteLater();

        const QDBusPendingReply<QVariantMap> reply = *self;
        if (reply.isError()) {
            const QDBusError error = reply.error();
            finish();
            if (error.name() == QLatin1String(userCancelError)) {
                Q_EMIT canceled();
            } else {
                Q_EMIT failed(i18n("Could not read the selected window. Make sure KWin is running and try again."));
            }
            return;
        }

        const QVariantMap info = reply.value();
        const int pid = info.value(QStringLiteral("pid")).toInt();
        if (pid > 0 && pid == QCoreApplication::applicationPid()) {
            finish();
            Q_EMIT failed(i18n("That window belongs to QuickBar's settings. Pick an application window instead."));
            return;
        }

        QString wmClass = info.value(QStringLiteral("resourceClass")).toString().trimmed();
        if (wmClass.isEmpty()) {
            wmClass = info.value(QStringLiteral("resourceName")).toString().trimmed();
        }
        if (wmClass.isEmpty()) {
            finish();
            Q_EMIT failed(i18n("The selected window does not report a WMClass."));
            return;
        }

        const QString name = resolveAppName(info, wmClass);
        finish();
        Q_EMIT captured(name, wmClass);
    });
}

void CustomMenuCapture::finish()
{
    if (m_busy) {
        m_busy = false;
        Q_EMIT busyChanged();
    }
}
