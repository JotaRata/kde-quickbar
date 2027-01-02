/*
    SPDX-FileCopyrightText: 2026 QuickBar contributors

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#pragma once

#include <QKeySequence>
#include <QObject>
#include <QString>
#include <QUrl>
#include <qqmlregistration.h>

// Stores custom menus outside the applet configuration so removing the widget
// does not lose them, and provides the read/write helpers used by the
// Custom Menus settings page for its per-application import/export buttons.
class CustomMenuStore : public QObject
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(QString storePath READ storePath CONSTANT)

public:
    explicit CustomMenuStore(QObject *parent = nullptr);

    QString storePath() const;

    Q_INVOKABLE QString loadStored() const;
    Q_INVOKABLE bool saveStored(const QString &json) const;

    Q_INVOKABLE QString readFile(const QUrl &url) const;
    Q_INVOKABLE bool writeFile(const QUrl &url, const QString &text) const;
    Q_INVOKABLE QUrl suggestedExportUrl(const QString &appName) const;
    Q_INVOKABLE QString normalizeShortcut(const QString &shortcut) const;
    Q_INVOKABLE QString shortcutToPortable(const QKeySequence &sequence) const;

    static QString storedPath();
    static QString loadStoredJson();
    static bool saveStoredJson(const QString &json);
};
