/*
    SPDX-FileCopyrightText: 2026 JotaRata <jjbarria.c@gmail.com>

    SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#pragma once

#include <QString>
#include <QtGlobal>

class QAction;
class QMenu;
class QObject;

// Normalized application identity for the active window. Values are lower
// cased and have a trailing ".desktop" removed, so patches can match without
// repeating that work. The window fields let a patch supply its own menu
// instead of relying on the app's DBusMenu export.
struct AppMenuPatchContext {
    QString appId;
    QString appName;
    QString genericName;
    quintptr windowId = 0;
    uint processId = 0;
};

// A per-application normalization pass for exported menus. The model handles
// traversal, change watching and re-application; a patch only decides when it
// applies and how to fix each action. A patch can also replace the whole menu
// when the application's DBusMenu export is unusable.
class AppMenuPatch
{
public:
    virtual ~AppMenuPatch() = default;

    // Short identifier, useful when adding more patches later.
    virtual QString id() const = 0;

    // Return true when this patch should be active for the given window.
    virtual bool matches(const AppMenuPatchContext &context) const = 0;

    // Called for every imported submenu action while this patch is active.
    // Must be idempotent: the model re-applies it on every menu refresh.
    virtual void apply(QAction *action) = 0;

    // Whether the model may eagerly announce menus to the app (DBusMenu
    // AboutToShow plus the "opened" event) for the root and every top-level
    // submenu. Firefox's XUL menubar exporter keeps re-exporting the whole
    // menu while an announced menu is considered open, so each layout update
    // turns into a feedback loop that makes the menu bar flicker. Patches for
    // those apps return false: the importer then only refreshes layouts for
    // eager preloads and sends the "opened" event for menus the user actually
    // opens.
    virtual bool announcesMenus() const
    {
        return true;
    }

    // Whether the importer should eagerly build submenus the exporter leaves
    // as placeholders ("Label Empty"). Zotero builds them on AboutToShow, so
    // priming them once keeps the preloaded tree stable. Firefox ignores
    // AboutToShow and builds them from "opened" when the user opens the menu,
    // so priming would only renumber ids without filling anything.
    virtual bool primesDynamicMenus() const
    {
        return true;
    }

    // True when this patch builds the menu itself instead of importing it
    // from the app's DBusMenu object.
    virtual bool providesMenu() const
    {
        return false;
    }

    // Build a replacement menu owned by `parent`. Returning nullptr lets the
    // model fall back to the regular DBusMenuImporter. Only called when
    // providesMenu() is true.
    virtual QMenu *createMenu(const AppMenuPatchContext &context, QObject *parent)
    {
        Q_UNUSED(context)
        Q_UNUSED(parent)
        return nullptr;
    }

    // Opaque identity for the menu this patch would provide. The model
    // rebuilds a provider-backed menu when the identity changes. Keep it
    // cheap and app-scoped: transient window/bus objects change while the
    // menu is on screen, and rebuilding then orphans the visible popup.
    // Empty means "unknown / only rebuild on demand".
    virtual QString menuIdentity(const AppMenuPatchContext &context) const
    {
        Q_UNUSED(context)
        return {};
    }
};
