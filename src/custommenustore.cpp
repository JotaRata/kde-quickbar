/*
    SPDX-FileCopyrightText: 2026 QuickBar contributors

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "custommenustore.h"

#include "custommenu.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>

namespace
{
QString appDataDir()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/quickbar");
}

QString sanitizeFileName(QString name)
{
    name = name.trimmed();
    name.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9._-]+")), QStringLiteral("-"));
    while (name.startsWith(QLatin1Char('-')) || name.startsWith(QLatin1Char('.'))) {
        name.remove(0, 1);
    }
    while (name.endsWith(QLatin1Char('-')) || name.endsWith(QLatin1Char('.'))) {
        name.chop(1);
    }
    if (name.isEmpty()) {
        name = QStringLiteral("custom-menu");
    }
    return name;
}
} // namespace

CustomMenuStore::CustomMenuStore(QObject *parent)
    : QObject(parent)
{
}

QString CustomMenuStore::storePath() const
{
    return storedPath();
}

QString CustomMenuStore::storedPath()
{
    return appDataDir() + QStringLiteral("/custom-menus.json");
}

QString CustomMenuStore::loadStoredJson()
{
    QFile file(storedPath());
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    return QString::fromUtf8(file.readAll());
}

bool CustomMenuStore::saveStoredJson(const QString &json)
{
    if (!QDir().mkpath(appDataDir())) {
        return false;
    }

    QSaveFile file(storedPath());
    if (!file.open(QIODevice::WriteOnly)) {
        return false;
    }
    const QByteArray data = json.toUtf8();
    if (file.write(data) != data.size()) {
        file.cancelWriting();
        return false;
    }
    return file.commit();
}

QString CustomMenuStore::loadStored() const
{
    return loadStoredJson();
}

bool CustomMenuStore::saveStored(const QString &json) const
{
    return saveStoredJson(json);
}

QString CustomMenuStore::readFile(const QUrl &url) const
{
    const QString path = url.isLocalFile() ? url.toLocalFile() : url.toString();
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    return QString::fromUtf8(file.readAll());
}

bool CustomMenuStore::writeFile(const QUrl &url, const QString &text) const
{
    const QString path = url.isLocalFile() ? url.toLocalFile() : url.toString();
    if (path.isEmpty()) {
        return false;
    }

    const QFileInfo info(path);
    if (!info.absolutePath().isEmpty() && !QDir().mkpath(info.absolutePath())) {
        return false;
    }

    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        return false;
    }
    const QByteArray data = text.toUtf8();
    if (file.write(data) != data.size()) {
        file.cancelWriting();
        return false;
    }
    return file.commit();
}

QUrl CustomMenuStore::suggestedExportUrl(const QString &appName) const
{
    QString dir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    if (dir.isEmpty()) {
        dir = QStandardPaths::writableLocation(QStandardPaths::HomeLocation);
    }
    const QString path = QDir(dir).filePath(sanitizeFileName(appName) + QStringLiteral("-quickbar-menu.json"));
    return QUrl::fromLocalFile(path);
}

QString CustomMenuStore::normalizeShortcut(const QString &shortcut) const
{
    return CustomMenu::normalizeShortcut(shortcut);
}

QString CustomMenuStore::shortcutToPortable(const QKeySequence &sequence) const
{
    return CustomMenu::portableShortcut(sequence);
}
