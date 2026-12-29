/*
    SPDX-FileCopyrightText: 2026 QuickBar contributors

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#pragma once

#include <QObject>
#include <QString>
#include <qqmlregistration.h>

// Lets the user pick an application window with KWin's interactive window
// selection (the same crosshair used by KWin Rules) and reports its WMClass
// and a friendly application name to the Custom Menus settings page.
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
    void captured(const QString &name, const QString &wmClass);
    void canceled();
    void failed(const QString &message);

private:
    void finish();

    bool m_busy = false;
};
