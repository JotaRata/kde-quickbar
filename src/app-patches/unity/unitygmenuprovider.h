/*
    SPDX-FileCopyrightText: 2026 JotaRata <jjbarria.c@gmail.com>

    SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#pragma once

#include "app-patches/appmenupatch.h"

class QMenu;
class QObject;

// Unity Editor's menubar is visible through org.gtk.Menus even when Plasma's
// gmenudbusmenuproxy cannot serve its submenus. This builds a QMenu straight
// from that API, without touching the DBusMenu import path used by other apps.
class UnityGMenuProvider
{
public:
    static QString menuIdentity(const AppMenuPatchContext &context);
    static QMenu *createMenu(const AppMenuPatchContext &context, QObject *parent);
};
