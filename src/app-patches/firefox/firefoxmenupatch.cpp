/*
    SPDX-FileCopyrightText: 2026 JotaRata <jjbarria.c@gmail.com>

    SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#include "firefoxmenupatch.h"

#include <QAction>
#include <QLatin1String>

QString FirefoxMenuPatch::id() const
{
    return QStringLiteral("firefox");
}

bool FirefoxMenuPatch::matches(const AppMenuPatchContext &context) const
{
    // The same DBusMenu exporter ships in release, ESR and developer builds;
    // their app ids are "firefox" or the reverse-DNS form, and the context is
    // already normalized to lowercase.
    auto matchesFirefox = [](const QString &value) {
        return value == QLatin1String("firefox")
            || value == QLatin1String("org.mozilla.firefox")
            || value.startsWith(QLatin1String("firefox-"))
            || value.startsWith(QLatin1String("firefox_"));
    };

    return matchesFirefox(context.appId)
        || context.appName == QLatin1String("firefox")
        || context.appName.startsWith(QLatin1String("firefox "));
}

void FirefoxMenuPatch::apply(QAction *action)
{
    // The exported actions are usable as-is; the popup closed because the
    // exporter renumbered every id while a lazy submenu was being opened.
    Q_UNUSED(action)
}

bool FirefoxMenuPatch::announcesMenus() const
{
    return false;
}

bool FirefoxMenuPatch::primesDynamicMenus() const
{
    // AboutToShow does not build Firefox's lazy popups and sending "opened"
    // for every placeholder at startup would churn the ids needlessly.
    return false;
}
