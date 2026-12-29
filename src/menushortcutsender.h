/*
    SPDX-FileCopyrightText: 2026 QuickBar contributors

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#pragma once

#include <QKeySequence>
#include <QMenu>
#include <QObject>

class MenuShortcutBridge : public QObject
{
    Q_OBJECT

public:
    explicit MenuShortcutBridge(QObject *parent = nullptr);

    void wireMenu(QMenu *menu);
};

class MenuShortcutSender
{
public:
    static bool sendToActiveWindow(const QKeySequence &sequence);
};
