/*
    SPDX-FileCopyrightText: 2026 QuickBar contributors

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "custommenu.h"

#include <QAction>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QKeySequence>
#include <QMenu>
#include <QRegularExpression>

namespace
{
constexpr int maxTreeDepth = 32;

bool isValidShortcut(const QKeySequence &sequence)
{
    return !sequence.isEmpty() && !sequence.toString(QKeySequence::PortableText).isEmpty();
}

QKeySequence parseShortcut(const QString &text)
{
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty()) {
        return {};
    }

    // An unrecognized localized token can still make fromString() return a
    // non-empty sequence containing an unknown key. Validate the parsed result
    // before accepting it so legacy NativeText strings can fall back below.
    const QKeySequence portable = QKeySequence::fromString(trimmed, QKeySequence::PortableText);
    if (isValidShortcut(portable)) {
        return portable;
    }

    const QKeySequence native = QKeySequence::fromString(trimmed, QKeySequence::NativeText);
    if (isValidShortcut(native)) {
        return native;
    }
    return {};
}

CustomMenuNode parseNode(const QJsonValue &value, bool topLevel, int depth)
{
    const QJsonObject object = value.toObject();
    const QString kind = object.value(QStringLiteral("kind")).toString();
    if (kind == QLatin1String("separator")) {
        // Separators are not allowed in the top-level menu bar; the caller
        // drops them. Nested separators are kept.
        Q_UNUSED(topLevel)
        return CustomMenuNode{CustomMenuNode::Kind::Separator, {}, {}, {}};
    }

    if (kind == QLatin1String("menu")) {
        CustomMenuNode node;
        node.kind = CustomMenuNode::Kind::Menu;
        node.label = object.value(QStringLiteral("label")).toString();
        if (depth < maxTreeDepth) {
            const QJsonArray children = object.value(QStringLiteral("children")).toArray();
            node.children.reserve(children.size());
            for (const QJsonValue &child : children) {
                if (!child.isObject()) {
                    continue;
                }
                const QString childKind = child.toObject().value(QStringLiteral("kind")).toString();
                if (childKind != QLatin1String("menu") && childKind != QLatin1String("action")
                    && childKind != QLatin1String("separator")) {
                    continue;
                }
                node.children.append(parseNode(child, false, depth + 1));
            }
        }
        return node;
    }

    if (kind == QLatin1String("action")) {
        CustomMenuNode node;
        node.kind = CustomMenuNode::Kind::Action;
        node.label = object.value(QStringLiteral("label")).toString();
        const QString rawShortcut = object.value(QStringLiteral("shortcut")).toString();
        const QString normalized = CustomMenu::normalizeShortcut(rawShortcut);
        node.shortcut = normalized.isEmpty() ? rawShortcut : normalized;
        return node;
    }

    return CustomMenuNode{CustomMenuNode::Kind::Separator, {}, {}, {}};
}

QVector<CustomMenuNode> parseTree(const QJsonValue &value, bool topLevel, int depth)
{
    QVector<CustomMenuNode> tree;
    if (!value.isArray()) {
        return tree;
    }
    const QJsonArray array = value.toArray();
    tree.reserve(array.size());
    for (const QJsonValue &entry : array) {
        if (!entry.isObject() || depth > maxTreeDepth) {
            continue;
        }
        const QString kind = entry.toObject().value(QStringLiteral("kind")).toString();
        if (kind != QLatin1String("menu") && kind != QLatin1String("action")
            && kind != QLatin1String("separator")) {
            continue;
        }
        const CustomMenuNode node = parseNode(entry, topLevel, depth);
        if (topLevel && node.kind == CustomMenuNode::Kind::Separator) {
            continue;
        }
        tree.append(node);
    }
    return tree;
}

bool normalizeTreeShortcuts(QJsonArray &nodes)
{
    bool changed = false;
    for (int i = 0; i < nodes.size(); ++i) {
        if (!nodes.at(i).isObject()) {
            continue;
        }
        QJsonObject node = nodes.at(i).toObject();
        const QString kind = node.value(QStringLiteral("kind")).toString();
        bool nodeChanged = false;
        if (kind == QLatin1String("action")) {
            const QString raw = node.value(QStringLiteral("shortcut")).toString();
            const QString normalized = CustomMenu::normalizeShortcut(raw);
            if (!normalized.isEmpty() && normalized != raw) {
                node.insert(QStringLiteral("shortcut"), normalized);
                nodeChanged = true;
            }
        } else if (kind == QLatin1String("menu") && node.value(QStringLiteral("children")).isArray()) {
            QJsonArray children = node.value(QStringLiteral("children")).toArray();
            if (normalizeTreeShortcuts(children)) {
                node.insert(QStringLiteral("children"), children);
                nodeChanged = true;
            }
        }
        if (nodeChanged) {
            nodes[i] = node;
            changed = true;
        }
    }
    return changed;
}

void populateMenu(QMenu *menu, const QVector<CustomMenuNode> &nodes)
{
    for (const CustomMenuNode &node : nodes) {
        switch (node.kind) {
        case CustomMenuNode::Kind::Separator:
            menu->addSeparator();
            break;
        case CustomMenuNode::Kind::Menu: {
            QMenu *submenu = menu->addMenu(node.label);
            populateMenu(submenu, node.children);
            break;
        }
        case CustomMenuNode::Kind::Action: {
            QAction *action = menu->addAction(node.label);
            if (!node.shortcut.isEmpty()) {
                const QKeySequence sequence = parseShortcut(node.shortcut);
                if (isValidShortcut(sequence)) {
                    action->setShortcut(sequence);
                }
            }
            break;
        }
        }
    }
}
} // namespace

namespace CustomMenu
{
QVector<CustomMenuApp> parse(const QString &json)
{
    QVector<CustomMenuApp> apps;
    if (json.trimmed().isEmpty()) {
        return apps;
    }

    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(json.toUtf8(), &error);
    if (error.error != QJsonParseError::NoError || !document.isArray()) {
        return apps;
    }

    const QJsonArray array = document.array();
    apps.reserve(array.size());
    for (const QJsonValue &value : array) {
        if (!value.isObject()) {
            continue;
        }
        const QJsonObject object = value.toObject();
        CustomMenuApp app;
        app.name = object.value(QStringLiteral("name")).toString();
        app.pattern = object.value(QStringLiteral("pattern")).toString();
        app.tree = parseTree(object.value(QStringLiteral("tree")), true, 0);
        apps.append(app);
    }
    return apps;
}

bool matches(const QString &pattern, const QString &applicationName)
{
    if (pattern.isEmpty() || applicationName.isEmpty()) {
        return false;
    }

    const QRegularExpression regex(pattern, QRegularExpression::CaseInsensitiveOption);
    if (regex.isValid()) {
        return regex.match(applicationName).hasMatch();
    }
    return applicationName.contains(pattern, Qt::CaseInsensitive);
}

QString normalizeShortcut(const QString &shortcut)
{
    const QKeySequence sequence = parseShortcut(shortcut);
    if (!isValidShortcut(sequence)) {
        return {};
    }
    return sequence.toString(QKeySequence::PortableText);
}

QString portableShortcut(const QKeySequence &sequence)
{
    if (!isValidShortcut(sequence)) {
        return {};
    }
    return sequence.toString(QKeySequence::PortableText);
}

QString normalizeJson(const QString &json)
{
    if (json.trimmed().isEmpty()) {
        return json;
    }

    QJsonParseError error;
    QJsonDocument document = QJsonDocument::fromJson(json.toUtf8(), &error);
    if (error.error != QJsonParseError::NoError || !document.isArray()) {
        return json;
    }

    QJsonArray apps = document.array();
    bool changed = false;
    for (int i = 0; i < apps.size(); ++i) {
        if (!apps.at(i).isObject()) {
            continue;
        }
        QJsonObject app = apps.at(i).toObject();
        if (!app.value(QStringLiteral("tree")).isArray()) {
            continue;
        }
        QJsonArray tree = app.value(QStringLiteral("tree")).toArray();
        if (normalizeTreeShortcuts(tree)) {
            app.insert(QStringLiteral("tree"), tree);
            apps[i] = app;
            changed = true;
        }
    }

    if (!changed) {
        return json;
    }
    return QString::fromUtf8(QJsonDocument(apps).toJson(QJsonDocument::Compact));
}

QMenu *create(const QVector<CustomMenuNode> &tree, QWidget *parent)
{
    if (tree.isEmpty()) {
        return nullptr;
    }

    auto *menu = new QMenu(parent);
    menu->setObjectName(QStringLiteral("quickbar-custom-menu"));
    populateMenu(menu, tree);
    if (menu->actions().isEmpty()) {
        delete menu;
        return nullptr;
    }
    return menu;
}
} // namespace CustomMenu
