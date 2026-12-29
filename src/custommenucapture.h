/*
    SPDX-FileCopyrightText: 2026 QuickBar contributors

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#pragma once

#include <QObject>
#include <QString>
#include <qqmlregistration.h>

namespace TaskManager
{
class TasksModel;
}

// Lets the user pick an application window with KWin's interactive window
// selection (the same crosshair used by KWin Rules) and reports its
// application name and a friendly display name to the Custom Menus settings
// page.
class CustomMenuCapture : public QObject
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)

public:
    explicit CustomMenuCapture(QObject *parent = nullptr);

    bool busy() const;

    Q_INVOKABLE void pickWindow();

Q_SIGNALS:
    void busyChanged();
    void captured(const QString &name, const QString &applicationName);
    void canceled();
    void failed(const QString &message);

private:
    void finish();

    bool m_busy = false;
    TaskManager::TasksModel *m_tasksModel = nullptr;
};
