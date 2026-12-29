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
#include <QModelIndex>
#include <QVariantMap>

#include <abstracttasksmodel.h>
#include <tasksmodel.h>

namespace
{
constexpr auto kwinService = "org.kde.KWin";
constexpr auto kwinPath = "/KWin";
constexpr auto kwinInterface = "org.kde.KWin";
constexpr auto queryWindowInfo = "queryWindowInfo";
constexpr auto userCancelError = "org.kde.KWin.Error.UserCancel";

QString appNameFromTask(const QModelIndex &index, TaskManager::TasksModel *model)
{
    if (!index.isValid() || !model) {
        return {};
    }

    QString name = model->data(index, TaskManager::AbstractTasksModel::AppName).toString();
    if (name.isEmpty()) {
        name = model->data(index, TaskManager::AbstractTasksModel::GenericName).toString();
    }
    if (name.isEmpty()) {
        QString appId = model->data(index, TaskManager::AbstractTasksModel::AppId).toString();
        if (!appId.isEmpty()) {
            if (appId.endsWith(QLatin1String(".desktop"))) {
                appId.chop(8);
            }
            const int lastDot = appId.lastIndexOf(QLatin1Char('.'));
            if (lastDot >= 0 && lastDot + 1 < appId.length()) {
                name = appId.mid(lastDot + 1);
            } else {
                name = appId;
            }
        }
    }
    if (name.isEmpty()) {
        name = model->data(index, Qt::DisplayRole).toString();
    }
    return name;
}

QString normalizedId(QString value)
{
    value = value.trimmed().toLower();
    if (value.endsWith(QLatin1String(".desktop"))) {
        value.chop(8);
    }
    return value;
}

QString applicationNameFromTaskModel(TaskManager::TasksModel *model, const QVariantMap &info, const QString &wmClass)
{
    if (!model) {
        return {};
    }

    QStringList windowIds;
    const auto addWindowId = [&windowIds](const QVariant &value) {
        const QString id = value.toString().trimmed();
        if (!id.isEmpty() && !windowIds.contains(id)) {
            windowIds.append(id);
        }
    };
    for (const char *key : {"uuid", "internalId", "windowId", "winId"}) {
        addWindowId(info.value(QLatin1String(key)));
    }

    const uint pid = info.value(QStringLiteral("pid")).toUInt();
    const QString resourceClass = normalizedId(info.value(QStringLiteral("resourceClass")).toString());
    const QString resourceName = normalizedId(info.value(QStringLiteral("resourceName")).toString());
    const QString desktopFile = normalizedId(info.value(QStringLiteral("desktopFile")).toString());

    QList<QModelIndex> pidCandidates;
    const int rows = model->rowCount();
    for (int row = 0; row < rows; ++row) {
        const QModelIndex index = model->index(row, 0);
        if (!index.isValid()) {
            continue;
        }

        const QVariantList winIds = model->data(index, TaskManager::AbstractTasksModel::WinIdList).toList();
        for (const QVariant &winId : winIds) {
            if (windowIds.contains(winId.toString().trimmed())) {
                return appNameFromTask(index, model);
            }
        }

        if (pid > 0 && model->data(index, TaskManager::AbstractTasksModel::AppPid).toUInt() == pid) {
            pidCandidates.append(index);
        }
    }

    auto pickPidCandidate = [&](const QList<QModelIndex> &candidates) -> QModelIndex {
        if (candidates.size() == 1) {
            return candidates.constFirst();
        }
        for (const QModelIndex &index : candidates) {
            const QString appId = normalizedId(model->data(index, TaskManager::AbstractTasksModel::AppId).toString());
            const QString appName = normalizedId(model->data(index, TaskManager::AbstractTasksModel::AppName).toString());
            const QStringList aliases = {appId, appName};
            for (const QString &alias : aliases) {
                if (alias.isEmpty()) {
                    continue;
                }
                if ((!desktopFile.isEmpty() && alias == desktopFile) || (!resourceClass.isEmpty() && alias == resourceClass)
                    || (!resourceName.isEmpty() && alias == resourceName) || (!wmClass.isEmpty() && alias == normalizedId(wmClass))) {
                    return index;
                }
            }
        }
        return {};
    };

    const QModelIndex selected = pickPidCandidate(pidCandidates);
    if (selected.isValid()) {
        return appNameFromTask(selected, model);
    }

    return {};
}

QString resolveFriendlyName(const QVariantMap &info, const QString &wmClass)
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

QString fallbackApplicationName(const QVariantMap &info, const QString &wmClass)
{
    const QString desktopFile = info.value(QStringLiteral("desktopFile")).toString().trimmed();
    if (!desktopFile.isEmpty()) {
        QString desktopName = desktopFile;
        if (desktopName.endsWith(QLatin1String(".desktop"))) {
            desktopName.chop(8);
        }
        if (KService::Ptr service = KService::serviceByDesktopName(desktopName)) {
            return service->name();
        }
        if (KService::Ptr service = KService::serviceByStorageId(desktopFile)) {
            return service->name();
        }
    }
    if (!wmClass.isEmpty()) {
        return wmClass;
    }
    if (!desktopFile.isEmpty()) {
        return desktopFile;
    }
    return info.value(QStringLiteral("caption")).toString().trimmed();
}
} // namespace

CustomMenuCapture::CustomMenuCapture(QObject *parent)
    : QObject(parent)
    , m_tasksModel(new TaskManager::TasksModel(this))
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

        QString applicationName = applicationNameFromTaskModel(m_tasksModel, info, wmClass);
        if (applicationName.isEmpty()) {
            applicationName = fallbackApplicationName(info, wmClass);
        }
        if (applicationName.isEmpty()) {
            finish();
            Q_EMIT failed(i18n("The selected window does not report an application name."));
            return;
        }

        QString name = resolveFriendlyName(info, wmClass);
        if (name.isEmpty()) {
            name = applicationName;
        }
        finish();
        Q_EMIT captured(name, applicationName);
    });
}

void CustomMenuCapture::finish()
{
    if (m_busy) {
        m_busy = false;
        Q_EMIT busyChanged();
    }
}
