/*
    SPDX-FileCopyrightText: 2026 JotaRata <jjbarria.c@gmail.com>

    SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#include "unitygmenuprovider.h"

#include <QAction>
#include <QCoreApplication>
#include <QDebug>
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QGuiApplication>
#include <QHash>
#include <QIcon>
#include <QKeySequence>
#include <QMenu>
#include <QSet>
#include <QString>
#include <QVariant>
#include <QVariantList>
#include <QVariantMap>

#include <tuple>

#if QT_CONFIG(xcb)
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#endif

// org.gtk.Menus.Start returns a(ua{sv}); Qt can unpack the nested a{sv}
// through this tuple. DescribeAll returns a{s(bgav)} where the "g" is the
// state type *signature*, not a variant value.
using GMenuSectionData = std::tuple<uint, uint, QList<QVariantMap>>;
using GMenuRefData = std::tuple<uint, uint>;
Q_DECLARE_METATYPE(GMenuSectionData)
Q_DECLARE_METATYPE(GMenuRefData)

namespace
{

struct MenuTarget {
    QString service;
    QString path;

    bool isValid() const
    {
        return !service.isEmpty() && !path.isEmpty();
    }

    bool operator==(const MenuTarget &other) const
    {
        return service == other.service && path == other.path;
    }
};

#if QT_CONFIG(xcb)
// Windows can disappear between XQueryTree() and the property reads below.
// Xlib's default handler treats such errors as fatal and exits the process,
// which kills plasmashell. The walk is read-only and a failure only means we
// fall back to the DBusMenu importer, so swallow every X error while it runs.
thread_local XErrorHandler s_previousXErrorHandler = nullptr;

int ignoreWindowWalkErrors(Display *, XErrorEvent *)
{
    return 0;
}

Display *openX11Display(bool &ownsDisplay)
{
    if (auto *x11 = qGuiApp->nativeInterface<QNativeInterface::QX11Application>()) {
        return x11->display();
    }
    Display *display = XOpenDisplay(nullptr);
    ownsDisplay = display != nullptr;
    return display;
}

QString readWindowTextProperty(Display *display, Window window, const char *propertyName)
{
    const Atom atom = XInternAtom(display, propertyName, True);
    if (atom == None) {
        return {};
    }

    Atom actualType = None;
    int format = 0;
    unsigned long itemCount = 0;
    unsigned long bytesAfter = 0;
    unsigned char *data = nullptr;
    QString value;
    if (XGetWindowProperty(display, window, atom, 0, 4096, False, AnyPropertyType, &actualType, &format, &itemCount, &bytesAfter, &data) == Success
        && data && format == 8) {
        value = QString::fromUtf8(reinterpret_cast<const char *>(data), static_cast<qsizetype>(itemCount));
    }
    if (data) {
        XFree(data);
    }
    return value;
}

quint32 readWindowPid(Display *display, Window window)
{
    const Atom atom = XInternAtom(display, "_NET_WM_PID", True);
    if (atom == None) {
        return 0;
    }

    Atom actualType = None;
    int format = 0;
    unsigned long itemCount = 0;
    unsigned long bytesAfter = 0;
    unsigned char *data = nullptr;
    quint32 pid = 0;
    if (XGetWindowProperty(display, window, atom, 0, 1, False, AnyPropertyType, &actualType, &format, &itemCount, &bytesAfter, &data) == Success
        && data && format == 32 && itemCount >= 1) {
        pid = reinterpret_cast<const quint32 *>(data)[0];
    }
    if (data) {
        XFree(data);
    }
    return pid;
}

Window readWindowIdProperty(Display *display, Window window, const char *propertyName)
{
    const Atom atom = XInternAtom(display, propertyName, True);
    if (atom == None) {
        return None;
    }

    Atom actualType = None;
    int format = 0;
    unsigned long itemCount = 0;
    unsigned long bytesAfter = 0;
    unsigned char *data = nullptr;
    Window value = None;
    if (XGetWindowProperty(display, window, atom, 0, 1, False, AnyPropertyType, &actualType, &format, &itemCount, &bytesAfter, &data) == Success
        && data && format == 32 && itemCount >= 1) {
        value = static_cast<Window>(reinterpret_cast<const quint32 *>(data)[0]);
    }
    if (data) {
        XFree(data);
    }
    return value;
}

MenuTarget menuTargetForX11Window(Display *display, Window window)
{
    return {readWindowTextProperty(display, window, "_GTK_UNIQUE_BUS_NAME"),
            readWindowTextProperty(display, window, "_GTK_MENUBAR_OBJECT_PATH")};
}

void findMenuTargetsInTree(Display *display, Window window, uint processId, QList<MenuTarget> &byPid, QList<MenuTarget> &byClass, int depth)
{
    if (depth > 6) {
        return;
    }

    const MenuTarget target = menuTargetForX11Window(display, window);
    if (target.isValid()) {
        if (processId && readWindowPid(display, window) == processId && !byPid.contains(target)) {
            byPid.append(target);
        }
        if (readWindowTextProperty(display, window, "WM_CLASS").contains(QLatin1String("unity"), Qt::CaseInsensitive)
            && !byClass.contains(target)) {
            byClass.append(target);
        }
    }

    Window unusedRoot = None;
    Window parent = None;
    Window *children = nullptr;
    unsigned int childCount = 0;
    if (XQueryTree(display, window, &unusedRoot, &parent, &children, &childCount) && children) {
        for (unsigned int i = 0; i < childCount; ++i) {
            findMenuTargetsInTree(display, children[i], processId, byPid, byClass, depth + 1);
        }
        XFree(children);
    }
}
#endif

QList<MenuTarget> resolveMenuTargets(const AppMenuPatchContext &context)
{
#if QT_CONFIG(xcb)
    if (QCoreApplication::closingDown()) {
        return {};
    }

    bool ownsDisplay = false;
    Display *display = openX11Display(ownsDisplay);
    if (!display) {
        return {};
    }

    s_previousXErrorHandler = XSetErrorHandler(ignoreWindowWalkErrors);

    QList<MenuTarget> targets;
    auto addTarget = [&targets](const MenuTarget &target) {
        if (target.isValid() && !targets.contains(target)) {
            targets.append(target);
        }
    };

    if (context.windowId) {
        addTarget(menuTargetForX11Window(display, static_cast<Window>(context.windowId)));
    }

    // On Wayland the task model exposes a KWin UUID, not an X11 WId. The
    // XWayland root still tracks the active client, which is the most precise
    // match for Unity's menu object.
    const Window root = DefaultRootWindow(display);
    const Window active = readWindowIdProperty(display, root, "_NET_ACTIVE_WINDOW");
    if (active != None) {
        addTarget(menuTargetForX11Window(display, active));
    }

    // Several Unity windows can share the PID. Keep every plausible target and
    // let createMenu() try them in order, skipping stale menu objects.
    QList<MenuTarget> byPid;
    QList<MenuTarget> byClass;
    findMenuTargetsInTree(display, root, context.processId, byPid, byClass, 0);
    for (const MenuTarget &target : byPid) {
        addTarget(target);
    }
    for (const MenuTarget &target : byClass) {
        addTarget(target);
    }

    // Flush pending X errors while the guard is still installed, then restore
    // whatever handler Qt/Xlib had before the walk.
    XSync(display, False);
    XSetErrorHandler(s_previousXErrorHandler);
    s_previousXErrorHandler = nullptr;

    if (ownsDisplay) {
        XCloseDisplay(display);
    }
    return targets;
#else
    Q_UNUSED(context)
    return {};
#endif
}

struct GMenuRef {
    uint subscription = 0;
    uint section = 0;
    bool valid = false;
};

GMenuRef readMenuRef(const QVariant &value)
{
    if (!value.canConvert<QDBusArgument>()) {
        return {};
    }
    QDBusArgument argument = value.value<QDBusArgument>();
    const GMenuRefData data = qdbus_cast<GMenuRefData>(argument);
    return {std::get<0>(data), std::get<1>(data), true};
}

struct GMenuSection {
    uint subscription = 0;
    uint section = 0;
    QList<QVariantMap> items;
};

QList<GMenuSection> loadSections(const QString &service, const QString &path, uint group)
{
    QDBusInterface menus(service, path, QStringLiteral("org.gtk.Menus"), QDBusConnection::sessionBus());
    const QDBusMessage reply = menus.call(QStringLiteral("Start"), QVariant::fromValue(QList<uint>{group}));
    if (reply.type() == QDBusMessage::ErrorMessage || reply.arguments().isEmpty()) {
        return {};
    }

    QDBusArgument argument = reply.arguments().constFirst().value<QDBusArgument>();
    const QList<GMenuSectionData> data = qdbus_cast<QList<GMenuSectionData>>(argument);
    QList<GMenuSection> sections;
    sections.reserve(data.size());
    for (const GMenuSectionData &entry : data) {
        sections.append({std::get<0>(entry), std::get<1>(entry), std::get<2>(entry)});
    }
    return sections;
}

QString actionName(const QVariantMap &item)
{
    QString name = item.value(QStringLiteral("action")).toString();
    if (name.isEmpty()) {
        name = item.value(QStringLiteral("submenu-action")).toString();
    }
    // The proxy strips this prefix because the Actions object exports the
    // bare names; Unity's GMenu items include it.
    if (name.startsWith(QLatin1String("unity."))) {
        name.remove(0, 6);
    }
    return name;
}

// Unity exports the GMenu items as "unity.<Name>" but (normally) activates
// the bare action name. Try both spellings, and resolve targets again at
// activation time: the Actions object can move to a different window object
// while a menu is still on screen, which previously failed with
// "Unknown action '<Name>'".
bool activateAction(const MenuTarget &target, const QStringList &names, const QVariant &parameter, QString *error)
{
    QDBusInterface actions(target.service, target.path, QStringLiteral("org.gtk.Actions"), QDBusConnection::sessionBus());
    if (!actions.isValid()) {
        if (error) {
            *error = actions.lastError().message();
        }
        return false;
    }
    actions.setTimeout(2000);

    QVariantList parameters;
    if (parameter.isValid()) {
        parameters.append(parameter);
    }
    for (const QString &name : names) {
        const QDBusMessage reply = actions.call(QStringLiteral("Activate"), name, parameters, QVariantMap{});
        if (reply.type() != QDBusMessage::ErrorMessage) {
            return true;
        }
        if (error) {
            *error = reply.errorMessage();
        }
    }
    return false;
}

QString keySequence(const QVariantMap &item)
{
    QString accel = item.value(QStringLiteral("accel")).toString();
    if (accel.isEmpty()) {
        return {};
    }
    accel.replace(QLatin1String("<Primary>"), QLatin1String("Ctrl+"));
    accel.replace(QLatin1String("<Control>"), QLatin1String("Ctrl+"));
    accel.replace(QLatin1String("<Shift>"), QLatin1String("Shift+"));
    accel.replace(QLatin1String("<Alt>"), QLatin1String("Alt+"));
    accel.replace(QLatin1String("<Super>"), QLatin1String("Meta+"));
    return accel;
}

class UnityMenuBuilder
{
public:
    UnityMenuBuilder(const AppMenuPatchContext &context, const MenuTarget &target)
        : m_context(context)
        , m_service(target.service)
        , m_path(target.path)
    {
    }

    QMenu *build(QObject *parent)
    {
        Q_UNUSED(parent)
        auto *menu = new QMenu;
        QSet<quint64> activeGroups;
        appendGroup(menu, 0, activeGroups, 0);
        if (menu->isEmpty()) {
            delete menu;
            return nullptr;
        }
        return menu;
    }

private:
    QList<GMenuSection> sectionsFor(uint group)
    {
        if (!m_sections.contains(group)) {
            m_sections.insert(group, loadSections(m_service, m_path, group));
        }
        return m_sections.value(group);
    }

    const GMenuSection *findSection(const QList<GMenuSection> &sections, uint sectionId) const
    {
        for (const GMenuSection &section : sections) {
            if (section.section == sectionId) {
                return &section;
            }
        }
        return nullptr;
    }

    static quint64 sectionKey(uint subscription, uint section)
    {
        return (static_cast<quint64>(subscription) << 32) | section;
    }

    void appendGroup(QMenu *menu, uint group, QSet<quint64> &activeGroups, int depth)
    {
        if (depth > 8 || activeGroups.contains(sectionKey(group, 0))) {
            return;
        }
        activeGroups.insert(sectionKey(group, 0));

        const QList<GMenuSection> sections = sectionsFor(group);
        const GMenuSection *root = findSection(sections, 0);
        if (root) {
            QSet<quint64> appended;
            for (const QVariantMap &item : root->items) {
                const GMenuRef ref = readMenuRef(item.value(QStringLiteral(":section")));
                if (!ref.valid) {
                    appendItem(menu, item, group, activeGroups, depth);
                    continue;
                }

                GMenuRef target = ref;
                QSet<quint64> followed;
                while (target.valid && !followed.contains(sectionKey(target.subscription, target.section))) {
                    followed.insert(sectionKey(target.subscription, target.section));
                    const QList<GMenuSection> targetSections = sectionsFor(target.subscription);
                    const GMenuSection *section = findSection(targetSections, target.section);
                    if (!section) {
                        break;
                    }
                    if (section->items.size() == 1) {
                        const GMenuRef next = readMenuRef(section->items.constFirst().value(QStringLiteral(":section")));
                        if (next.valid) {
                            target = next;
                            continue;
                        }
                    }
                    const quint64 key = sectionKey(target.subscription, target.section);
                    if (!appended.contains(key)) {
                        appended.insert(key);
                        if (!menu->isEmpty()) {
                            menu->addSeparator();
                        }
                        appendItems(menu, section->items, target.subscription, activeGroups, depth);
                    }
                    break;
                }
            }
        } else {
            for (const GMenuSection &section : sections) {
                appendItems(menu, section.items, group, activeGroups, depth);
            }
        }

        activeGroups.remove(sectionKey(group, 0));
    }

    void appendItems(QMenu *menu, const QList<QVariantMap> &items, uint group, QSet<quint64> &activeGroups, int depth)
    {
        for (const QVariantMap &item : items) {
            appendItem(menu, item, group, activeGroups, depth);
        }
    }

    void appendItem(QMenu *menu, const QVariantMap &item, uint group, QSet<quint64> &activeGroups, int depth)
    {
        const GMenuRef submenu = readMenuRef(item.value(QStringLiteral(":submenu")));
        const QString label = item.value(QStringLiteral("label")).toString();
        QString rawName = item.value(QStringLiteral("action")).toString();
        if (rawName.isEmpty()) {
            rawName = item.value(QStringLiteral("submenu-action")).toString();
        }
        const QString name = actionName(item);

        if (!submenu.valid && label.isEmpty() && name.isEmpty()) {
            menu->addSeparator();
            return;
        }

        auto *action = new QAction(label.isEmpty() ? name : label, menu);
        const QString iconName = item.value(QStringLiteral("icon-name")).toString();
        if (!iconName.isEmpty()) {
            action->setIcon(QIcon::fromTheme(iconName));
        }
        const QString accel = keySequence(item);
        if (!accel.isEmpty()) {
            action->setShortcut(QKeySequence::fromString(accel));
        }

        if (submenu.valid) {
            auto *child = new QMenu(menu);
            appendGroup(child, submenu.subscription, activeGroups, depth + 1);
            if (!child->isEmpty()) {
                action->setMenu(child);
            } else {
                delete child;
            }
        } else if (!name.isEmpty()) {
            // Unity's exported action metadata marks many plain commands as
            // disabled while its own menu bar keeps them usable. Mirror the
            // old Unity patch: prefer a usable menu over broken metadata.
            action->setEnabled(true);
            const QVariant parameter = item.value(QStringLiteral("target"));
            QStringList names{name};
            if (!rawName.isEmpty() && rawName != name) {
                names.append(rawName);
            }
            const MenuTarget builtTarget{m_service, m_path};
            // Do not capture `this`: the builder is gone once createMenu()
            // returns, but the action lives on inside the menu.
            // Use the action itself as context: menus can be released/rebuilt
            // while the popup still shows the action, and a menu-context
            // connection is dropped with it (leaving clickable dead items).
            QObject::connect(action, &QAction::triggered, action, [context = m_context, builtTarget, names, parameter] {
                QString error;
                if (activateAction(builtTarget, names, parameter, &error)) {
                    return;
                }
                // The menu may have been built from a window object that Unity
                // has since replaced. Resolve the menu targets again and use
                // whichever one currently exports the action.
                const QList<MenuTarget> targets = resolveMenuTargets(context);
                for (const MenuTarget &target : targets) {
                    if (target == builtTarget) {
                        continue;
                    }
                    if (activateAction(target, names, parameter, &error)) {
                        return;
                    }
                }
                qWarning() << "QuickBar Unity: Activate failed" << builtTarget.service << builtTarget.path << names.constFirst()
                           << error;
            });
        }

        menu->addAction(action);
        Q_UNUSED(group)
    }

    AppMenuPatchContext m_context;
    QString m_service;
    QString m_path;
    QHash<uint, QList<GMenuSection>> m_sections;
};

} // namespace

QString UnityGMenuProvider::menuIdentity(const AppMenuPatchContext &context)
{
    // Only the process matters for menu structure. GTK apps export several
    // window objects and create/destroy them constantly (dialogs, popups),
    // while the menubar content stays the same. Keying on the bus name and
    // object path made the model rebuild the whole menu on every update,
    // deleting menus that were still on screen. Activation resolves the
    // current object path on its own, so an app-level identity is enough.
    if (!context.processId) {
        return {};
    }
    return QString::number(context.processId);
}

QMenu *UnityGMenuProvider::createMenu(const AppMenuPatchContext &context, QObject *parent)
{
    for (const MenuTarget &target : resolveMenuTargets(context)) {
        UnityMenuBuilder builder(context, target);
        if (QMenu *menu = builder.build(parent)) {
            return menu;
        }
    }
    return nullptr;
}
