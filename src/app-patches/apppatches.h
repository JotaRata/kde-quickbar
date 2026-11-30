/*
    SPDX-FileCopyrightText: 2026 JotaRata <jjbarria.c@gmail.com>

    SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#pragma once

#include "appmenupatch.h"

#include <memory>
#include <vector>

// Registry of known application patches. Add new entries here as they are
// implemented; the model activates the first patch whose matches() returns
// true for the current window.
std::vector<std::unique_ptr<AppMenuPatch>> createAppMenuPatches();
