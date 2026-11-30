/*
    SPDX-FileCopyrightText: 2026 JotaRata <jjbarria.c@gmail.com>

    SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#include "apppatches.h"

#include "unity/unitymenupatch.h"

std::vector<std::unique_ptr<AppMenuPatch>> createAppMenuPatches()
{
    std::vector<std::unique_ptr<AppMenuPatch>> patches;
    patches.emplace_back(std::make_unique<UnityMenuPatch>());
    return patches;
}
