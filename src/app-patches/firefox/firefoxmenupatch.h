/*
    SPDX-FileCopyrightText: 2026 JotaRata <jjbarria.c@gmail.com>

    SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#pragma once

#include "app-patches/appmenupatch.h"

// Firefox uses the same XUL menubar exporter as Zotero, but builds bookmark,
// history and container-tab popups from the "opened" event. Building one
// renumbers every item id; the importer now re-keys the existing QActions so
// the open popup survives. Eager announcements would build every popup while
// the menubar loads and keep re-exporting it, so Firefox opts out of them and
// relies on the "opened" event QuickBar sends when the user actually opens a
// menu. Its exporter ignores AboutToShow, so placeholder priming is disabled.
class FirefoxMenuPatch final : public AppMenuPatch
{
public:
    QString id() const override;
    bool matches(const AppMenuPatchContext &context) const override;
    void apply(QAction *action) override;
    bool announcesMenus() const override;
    bool primesDynamicMenus() const override;
};
