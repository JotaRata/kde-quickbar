/*
    SPDX-FileCopyrightText: 2026 JotaRata <jjbarria.c@gmail.com>

    SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#include "unitymenupatch.h"

#include "unitygmenuprovider.h"

#include <QAction>
#include <QLatin1String>
#include <QMenu>
#include <QObject>

QString UnityMenuPatch::id() const
{
    return QStringLiteral("unity");
}

bool UnityMenuPatch::matches(const AppMenuPatchContext &context) const
{
    auto matchesUnityEditor = [](const QString &value) {
        return value == QLatin1String("unity")
            || value == QLatin1String("unityhub")
            || value.startsWith(QLatin1String("unityhub-unity-editor"))
            || value.contains(QLatin1String("unity editor"));
    };

    return matchesUnityEditor(context.appId) || matchesUnityEditor(context.appName) || matchesUnityEditor(context.genericName);
}

void UnityMenuPatch::apply(QAction *action)
{
    if (!action || action->isSeparator() || action->isEnabled()) {
        return;
    }

    // A disabled Unity action is part of the broken export. Clear the
    // accompanying checkbox state before making the command usable again.
    if (action->isCheckable()) {
        action->setChecked(false);
        action->setCheckable(false);
    }
    action->setEnabled(true);
}

bool UnityMenuPatch::providesMenu() const
{
    // Plasma's gmenudbusmenuproxy can show Unity's top-level labels but never
    // completes the lazy submenu subscriptions. Use Unity's GMenu directly.
    return true;
}

QMenu *UnityMenuPatch::createMenu(const AppMenuPatchContext &context, QObject *parent)
{
    // If Unity did not publish its GMenu properties, fall back to the normal
    // DBusMenuImporter path instead of showing no menu at all.
    return UnityGMenuProvider::createMenu(context, parent);
}

QString UnityMenuPatch::menuIdentity(const AppMenuPatchContext &context) const
{
    return UnityGMenuProvider::menuIdentity(context);
}
