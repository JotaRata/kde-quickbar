/*
    SPDX-FileCopyrightText: 2026 QuickBar contributors

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#pragma once

#include <QKeySequence>
#include <QString>
#include <QVector>

class QMenu;
class QWidget;

struct CustomMenuNode {
    enum class Kind {
        Menu,
        Action,
        Separator,
    };

    Kind kind = Kind::Action;
    QString label;
    QString shortcut;
    QVector<CustomMenuNode> children;
};

struct CustomMenuApp {
    QString name;
    QString pattern;
    QVector<CustomMenuNode> tree;
};

namespace CustomMenu
{
QVector<CustomMenuApp> parse(const QString &json);

// Case-insensitive regex; an invalid regex falls back to a case-insensitive
// literal substring match. Empty patterns or names never match.
bool matches(const QString &pattern, const QString &applicationName);

// Converts a shortcut to the locale-independent PortableText form. Accepts
// both portable shortcuts and legacy NativeText shortcuts (for example
// localized key names saved by older versions).
QString normalizeShortcut(const QString &shortcut);
QString portableShortcut(const QKeySequence &sequence);

QMenu *create(const QVector<CustomMenuNode> &tree, QWidget *parent = nullptr);
} // namespace CustomMenu
