/*
    SPDX-FileCopyrightText: 2026 JotaRata <jjbarria.c@gmail.com>

    SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#pragma once

#include "app-patches/appmenupatch.h"

// Unity Editor exports its GMenu actions as disabled and often with a bogus
// boolean state, although its own menu bar shows plain enabled commands.
class UnityMenuPatch final : public AppMenuPatch
{
public:
    QString id() const override;
    bool matches(const AppMenuPatchContext &context) const override;
    void apply(QAction *action) override;
    bool providesMenu() const override;
    QMenu *createMenu(const AppMenuPatchContext &context, QObject *parent) override;
    QString menuIdentity(const AppMenuPatchContext &context) const override;
};
