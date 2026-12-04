/*
    SPDX-FileCopyrightText: 2026 JotaRata <jjbarria.c@gmail.com>

    SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#include "zoteromenupatch.h"

#include <QAction>
#include <QLatin1String>

QString ZoteroMenuPatch::id() const
{
    return QStringLiteral("zotero");
}

bool ZoteroMenuPatch::matches(const AppMenuPatchContext &context) const
{
    return context.appId == QLatin1String("zotero")
        || context.appName == QLatin1String("zotero")
        || context.appName.startsWith(QLatin1String("zotero "));
}

void ZoteroMenuPatch::apply(QAction *action)
{
    // The imported actions are usable as-is; the flicker comes from the
    // importer announcing menus, not from their individual properties.
    Q_UNUSED(action)
}

bool ZoteroMenuPatch::announcesMenus() const
{
    return false;
}
