/*
    SPDX-FileCopyrightText: 2026 JotaRata <jjbarria.c@gmail.com>

    SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#pragma once

#include "app-patches/appmenupatch.h"

// Zotero uses Firefox's XUL menubar, whose DBusMenu exporter treats the
// "opened" event as a stateful menu-open: while a menu is announced as open it
// keeps re-exporting the whole menubar. The importer's eager announcements
// then feed every layout update back into another announcement, making
// QuickBar's menu bar blink and preventing interaction with its entries.
class ZoteroMenuPatch final : public AppMenuPatch
{
public:
    QString id() const override;
    bool matches(const AppMenuPatchContext &context) const override;
    void apply(QAction *action) override;
    bool announcesMenus() const override;
};
