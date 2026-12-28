/* This file is part of the dbusmenu-qt library
    SPDX-FileCopyrightText: 2009 Canonical
    SPDX-FileContributor: Aurelien Gateau <aurelien.gateau@canonical.com>

    SPDX-License-Identifier: LGPL-2.0-or-later
*/
#include "dbusmenuimporter.h"

#include "debug.h"

// Qt
#include <QActionGroup>
#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusReply>
#include <QDBusVariant>
#include <QDebug>
#include <QFont>
#include <QHash>
#include <QMenu>
#include <QPointer>
#include <QSet>
#include <QTime>
#include <QTimer>
#include <QToolButton>
#include <QWidgetAction>

// Local
#include "dbusmenushortcut_p.h"
#include "dbusmenutypes_p.h"
#include "utils_p.h"

// Generated
#include "dbusmenu_interface.h"

// #define BENCHMARK
#ifdef BENCHMARK
static QTime sChrono;
#endif

#define DMRETURN_IF_FAIL(cond)                                                                                                                                 \
    if (!(cond)) {                                                                                                                                             \
        qCWarning(DBUSMENUQT) << "Condition failed: " #cond;                                                                                                   \
        return;                                                                                                                                                \
    }

static constexpr const char *DBUSMENU_PROPERTY_ID = "_dbusmenu_id";
static constexpr const char *DBUSMENU_PROPERTY_PENDING_REMOVAL = "_dbusmenu_pending_removal";
static constexpr const char *DBUSMENU_PROPERTY_ICON_NAME = "_dbusmenu_icon_name";
static constexpr const char *DBUSMENU_PROPERTY_ICON_DATA_HASH = "_dbusmenu_icon_data_hash";
static constexpr const char *DBUSMENU_PROPERTY_TOGGLE_TYPE = "_dbusmenu_toggle_type";

static QAction *createKdeTitle(QAction *action, QWidget *parent)
{
    auto *titleWidget = new QToolButton(nullptr);
    QFont font = titleWidget->font();
    font.setBold(true);
    titleWidget->setFont(font);
    titleWidget->setIcon(action->icon());
    titleWidget->setText(action->text());
    titleWidget->setDown(true);
    titleWidget->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);

    auto *titleAction = new QWidgetAction(parent);
    titleAction->setDefaultWidget(titleWidget);
    return titleAction;
}

class DBusMenuImporterPrivate
{
public:
    DBusMenuImporter *q;

    DBusMenuInterface *m_interface;
    QMenu *m_menu = nullptr;
    bool m_announcesMenus = true;
    bool m_primesDynamicMenus = false;
    int m_primeRounds = 0;
    bool m_primeInFlight = false;
    int m_pendingRefreshes = 0;
    QHash<QString, int> m_primeAttempts;
    using ActionForId = QMap<int, QAction *>;
    ActionForId m_actionForId;
    QTimer m_pendingLayoutUpdateTimer;

    QSet<int> m_idsRefreshedByAboutToShow;
    QSet<int> m_pendingLayoutUpdates;

    /**
     * The action whose menu a pending GetLayout will populate. Resolving it
     * when the request is issued (instead of by id when the reply arrives)
     * matters because exporters may renumber every id while the request is in
     * flight, and QuickBar's FullView proxy replaces the action's menu with
     * its own popup.
     */
    struct RefreshTarget {
        QPointer<QAction> action;
        QPointer<QMenu> rootMenu;
    };
    QHash<QDBusPendingCallWatcher *, RefreshTarget> m_refreshTargets;

    QDBusPendingCallWatcher *refresh(int id)
    {
        ++m_pendingRefreshes;
        auto call = m_interface->GetLayout(id, 1, QStringList());
        auto *watcher = new QDBusPendingCallWatcher(call, q);
        watcher->setProperty(DBUSMENU_PROPERTY_ID, id);
        RefreshTarget target;
        if (id == 0) {
            target.rootMenu = q->menu();
        } else {
            target.action = m_actionForId.value(id);
        }
        m_refreshTargets.insert(watcher, target);
        QObject::connect(watcher, &QDBusPendingCallWatcher::finished, q, &DBusMenuImporter::slotGetLayoutFinished);

        return watcher;
    }

    QMenu *createMenu(QWidget *parent)
    {
        QMenu *menu = q->createMenu(parent);
        return menu;
    }

    /**
     * Init all the immutable action properties here
     * TODO: Document immutable properties?
     *
     * Note: we remove properties we handle from the map (using QMap::take()
     * instead of QMap::value()) to avoid warnings about these properties in
     * updateAction()
     */
    QAction *createAction(int id, const QVariantMap &_map, QWidget *parent)
    {
        QVariantMap map = _map;
        auto *action = new QAction(parent);
        action->setProperty(DBUSMENU_PROPERTY_ID, id);

        QString type = map.take(QStringLiteral("type")).toString();
        if (type == QLatin1String("separator")) {
            action->setSeparator(true);
        }

        if (map.take(QStringLiteral("children-display")).toString() == QLatin1String("submenu")) {
            QMenu *menu = createMenu(parent);
            action->setMenu(menu);
        }

        QString toggleType = map.take(QStringLiteral("toggle-type")).toString();
        if (!toggleType.isEmpty()) {
            action->setCheckable(true);
            action->setProperty(DBUSMENU_PROPERTY_TOGGLE_TYPE, toggleType);
        }

        bool isKdeTitle = map.take(QStringLiteral("x-kde-title")).toBool();
        updateAction(action, map, map.keys());

        if (isKdeTitle) {
            const QVariant idProperty = action->property(DBUSMENU_PROPERTY_ID);
            action = createKdeTitle(action, parent);
            // Keep the id marker on the returned action: the refresh code
            // uses it to tell imported actions apart from QMenu internals.
            action->setProperty(DBUSMENU_PROPERTY_ID, idProperty);
        }

        return action;
    }

    /**
     * Whether the user can currently see the action. It may be shown by a
     * QMenu other than the one it was created for: QuickBar's FullView proxy
     * moves a menu's actions into its own popup while their QObject parent
     * stays the source menu.
     */
    static bool actionIsVisible(QAction *action)
    {
        if (action->menu() && action->menu()->isVisible()) {
            return true;
        }
        const auto objects = action->associatedObjects();
        for (QObject *object : objects) {
            if (auto *menu = qobject_cast<QMenu *>(object); menu && menu->isVisible()) {
                return true;
            }
        }
        return false;
    }

    /**
     * Whether an action from the previous layout can stand in for a newly
     * imported item. Firefox renumbers its whole menu tree when it builds a
     * lazy popup, so the same element comes back under a different id.
     */
    static bool itemMatchesAction(const DBusMenuLayoutItem &item, QAction *action)
    {
        const QVariantMap &properties = item.properties;
        const bool separator = properties.value(QStringLiteral("type")).toString() == QLatin1String("separator");
        if (action->isSeparator() != separator) {
            return false;
        }
        if (separator) {
            return true;
        }
        const bool submenu = properties.value(QStringLiteral("children-display")).toString() == QLatin1String("submenu");
        if ((action->menu() != nullptr) != submenu) {
            return false;
        }
        const QString label = swapMnemonicChar(properties.value(QStringLiteral("label")).toString(), u'_', u'&');
        return action->text() == label;
    }

    static QAction *takeReusableAction(QList<QAction *> &candidates, const DBusMenuLayoutItem &item)
    {
        for (int i = 0; i < candidates.size(); ++i) {
            if (itemMatchesAction(item, candidates.at(i))) {
                return candidates.takeAt(i);
            }
        }
        return nullptr;
    }

    /**
     * Radio items must share one exclusive QActionGroup per contiguous block,
     * otherwise Qt cannot uncheck the previously selected item. Exporters do
     * not reliably reset the old item's toggle-state, so enforce it here.
     */
    void rebuildRadioGroups(QMenu *menu)
    {
        const auto oldGroups = menu->findChildren<QActionGroup *>(QString(), Qt::FindDirectChildrenOnly);
        qDeleteAll(oldGroups);

        QActionGroup *group = nullptr;
        const auto actions = menu->actions();
        for (QAction *action : actions) {
            const bool isRadio = !action->isSeparator()
                && action->property(DBUSMENU_PROPERTY_TOGGLE_TYPE).toString() == QLatin1String("radio");
            if (!isRadio) {
                group = nullptr;
                continue;
            }
            if (!group) {
                group = new QActionGroup(menu);
                group->setExclusive(true);
            }
            group->addAction(action);
        }
    }

    bool isUnpopulatedMenu(QMenu *menu) const
    {
        const auto actions = menu->actions();
        if (actions.isEmpty()) {
            return true;
        }
        if (actions.size() == 1) {
            QAction *action = actions.first();
            // Firefox's exporter represents a popup whose contents have not
            // been built yet with a single placeholder entry.
            return !action->isSeparator() && !action->menu()
                && (action->text().isEmpty() || action->text() == QLatin1String("Label Empty"));
        }
        return false;
    }

    QMenu *findUnpopulatedMenu(QMenu *menu, const QString &path, QString *pathOut) const
    {
        const auto actions = menu->actions();
        for (QAction *action : actions) {
            QMenu *submenu = action->menu();
            if (!submenu) {
                continue;
            }
            const QString subPath = path.isEmpty() ? action->text() : path + QStringLiteral(" > ") + action->text();
            if (isUnpopulatedMenu(submenu) && m_primeAttempts.value(subPath, 0) < 2) {
                if (pathOut) {
                    *pathOut = subPath;
                }
                return submenu;
            }
            QString foundPath;
            if (QMenu *found = findUnpopulatedMenu(submenu, subPath, &foundPath)) {
                if (pathOut) {
                    *pathOut = foundPath;
                }
                return found;
            }
        }
        return nullptr;
    }

    void primeDynamicMenus(DBusMenuImporter *q)
    {
        if (!m_primesDynamicMenus || m_primeInFlight) {
            return;
        }
        QString path;
        QMenu *menu = findUnpopulatedMenu(q->menu(), QString(), &path);
        if (!menu) {
            m_primeRounds = 0;
            return;
        }
        if (m_primeRounds >= 32) {
            return;
        }
        QAction *action = menu->menuAction();
        if (!action) {
            return;
        }
        const int id = action->property(DBUSMENU_PROPERTY_ID).toInt();
        ++m_primeAttempts[path];
        ++m_primeRounds;
        m_primeInFlight = true;
        auto call = m_interface->AboutToShow(id);
        auto *watcher = new QDBusPendingCallWatcher(call, q);
        watcher->setProperty(DBUSMENU_PROPERTY_ID, id);
        QObject::connect(watcher, &QDBusPendingCallWatcher::finished, q, [this](QDBusPendingCallWatcher *w) {
            w->deleteLater();
            m_primeInFlight = false;
            refresh(0);
        });
    }

    /**
     * Update mutable properties of an action. A property may be listed in
     * requestedProperties but not in map, this means we should use the default value
     * for this property.
     *
     * @param action the action to update
     * @param map holds the property values
     * @param requestedProperties which properties has been requested
     */
    void updateAction(QAction *action, const QVariantMap &map, const QStringList &requestedProperties)
    {
        for (const QString &key : requestedProperties) {
            updateActionProperty(action, key, map.value(key));
        }
    }

    void updateActionProperty(QAction *action, const QString &key, const QVariant &value)
    {
        if (key == QLatin1String("label")) {
            updateActionLabel(action, value);
        } else if (key == QLatin1String("enabled")) {
            updateActionEnabled(action, value);
        } else if (key == QLatin1String("toggle-state")) {
            updateActionChecked(action, value);
        } else if (key == QLatin1String("icon-name")) {
            updateActionIconByName(action, value);
        } else if (key == QLatin1String("icon-data")) {
            updateActionIconByData(action, value);
        } else if (key == QLatin1String("visible")) {
            updateActionVisible(action, value);
        } else if (key == QLatin1String("shortcut")) {
            updateActionShortcut(action, value);
        } else {
            qDebug(DBUSMENUQT) << "Unhandled property update" << key;
        }
    }

    void updateActionLabel(QAction *action, const QVariant &value)
    {
        QString text = swapMnemonicChar(value.toString(), u'_', u'&');
        action->setText(text);
    }

    void updateActionEnabled(QAction *action, const QVariant &value)
    {
        action->setEnabled(value.isValid() ? value.toBool() : true);
    }

    void updateActionChecked(QAction *action, const QVariant &value)
    {
        if (action->isCheckable() && value.isValid()) {
            action->setChecked(value.toInt() == 1);
        }
    }

    void updateActionIconByName(QAction *action, const QVariant &value)
    {
        const QString iconName = value.toString();
        const QString previous = action->property(DBUSMENU_PROPERTY_ICON_NAME).toString();
        if (previous == iconName) {
            return;
        }
        action->setProperty(DBUSMENU_PROPERTY_ICON_NAME, iconName);
        if (iconName.isEmpty()) {
            action->setIcon(QIcon());
            return;
        }
        action->setIcon(q->iconForName(iconName));
    }

    void updateActionIconByData(QAction *action, const QVariant &value)
    {
        const QByteArray data = value.toByteArray();
        uint dataHash = qHash(data);
        uint previousDataHash = action->property(DBUSMENU_PROPERTY_ICON_DATA_HASH).toUInt();
        if (previousDataHash == dataHash) {
            return;
        }
        action->setProperty(DBUSMENU_PROPERTY_ICON_DATA_HASH, dataHash);
        QPixmap pix;
        if (!pix.loadFromData(data)) {
            qDebug(DBUSMENUQT) << "Failed to decode icon-data property for action" << action->text();
            action->setIcon(QIcon());
            return;
        }
        action->setIcon(QIcon(pix));
    }

    void updateActionVisible(QAction *action, const QVariant &value)
    {
        action->setVisible(value.isValid() ? value.toBool() : true);
    }

    void updateActionShortcut(QAction *action, const QVariant &value)
    {
        auto arg = value.value<QDBusArgument>();
        DBusMenuShortcut dmShortcut;
        arg >> dmShortcut;
        QKeySequence keySequence = dmShortcut.toKeySequence();
        action->setShortcut(keySequence);
    }

    QMenu *menuForId(int id) const
    {
        if (id == 0) {
            return q->menu();
        }
        QAction *action = m_actionForId.value(id);
        if (!action) {
            return nullptr;
        }
        return action->menu();
    }

    void slotItemsPropertiesUpdated(const DBusMenuItemList &updatedList, const DBusMenuItemKeysList &removedList);

    void sendEvent(int id, const QString &eventId)
    {
        m_interface->Event(id, eventId, QDBusVariant(QString()), 0u);
    }
};

DBusMenuImporter::DBusMenuImporter(const QString &service, const QString &path, QObject *parent)
    : QObject(parent)
    , d(new DBusMenuImporterPrivate)
{
    DBusMenuTypes_register();

    d->q = this;
    d->m_interface = new DBusMenuInterface(service, path, QDBusConnection::sessionBus(), this);

    d->m_pendingLayoutUpdateTimer.setSingleShot(true);
    connect(&d->m_pendingLayoutUpdateTimer, &QTimer::timeout, this, &DBusMenuImporter::processPendingLayoutUpdates);

    connect(d->m_interface, &DBusMenuInterface::LayoutUpdated, this, &DBusMenuImporter::slotLayoutUpdated);
    connect(d->m_interface, &DBusMenuInterface::ItemActivationRequested, this, &DBusMenuImporter::slotItemActivationRequested);
    connect(d->m_interface,
            &DBusMenuInterface::ItemsPropertiesUpdated,
            this,
            [this](const DBusMenuItemList &updatedList, const DBusMenuItemKeysList &removedList) {
                d->slotItemsPropertiesUpdated(updatedList, removedList);
            });

    d->refresh(0);
}

DBusMenuImporter::~DBusMenuImporter()
{
    // Do not use "delete d->m_menu": even if we are being deleted we should
    // leave enough time for the menu to finish what it was doing, for example
    // if it was being displayed.
    if (d->m_menu) {
        // If StatusNotifierItemSource is gone before PlasmaDBusMenuImporter::menuUpdated, there is no menu
        d->m_menu->deleteLater();
    }
    delete d;
}

void DBusMenuImporter::slotLayoutUpdated(uint revision, int parentId)
{
    Q_UNUSED(revision)
    if (d->m_idsRefreshedByAboutToShow.remove(parentId)) {
        return;
    }
    d->m_pendingLayoutUpdates << parentId;
    if (!d->m_pendingLayoutUpdateTimer.isActive()) {
        d->m_pendingLayoutUpdateTimer.start();
    }
}

void DBusMenuImporter::processPendingLayoutUpdates()
{
    const QSet<int> ids = d->m_pendingLayoutUpdates;
    d->m_pendingLayoutUpdates.clear();
    for (int id : ids) {
        d->refresh(id);
    }
}

QMenu *DBusMenuImporter::menu() const
{
    if (!d->m_menu) {
        d->m_menu = d->createMenu(nullptr);
    }
    return d->m_menu;
}

void DBusMenuImporterPrivate::slotItemsPropertiesUpdated(const DBusMenuItemList &updatedList, const DBusMenuItemKeysList &removedList)
{
    for (const DBusMenuItem &item : updatedList) {
        QAction *action = m_actionForId.value(item.id);
        if (!action) {
            // We don't know this action. It probably is in a menu we haven't fetched yet.
            continue;
        }

        QVariantMap::ConstIterator it = item.properties.constBegin(), end = item.properties.constEnd();
        for (; it != end; ++it) {
            updateActionProperty(action, it.key(), it.value());
        }
    }

    for (const DBusMenuItemKeys &item : removedList) {
        QAction *action = m_actionForId.value(item.id);
        if (!action) {
            // We don't know this action. It probably is in a menu we haven't fetched yet.
            continue;
        }

        const auto properties{item.properties};
        for (const QString &key : properties) {
            updateActionProperty(action, key, QVariant());
        }
    }
}

QAction *DBusMenuImporter::actionForId(int id) const
{
    return d->m_actionForId.value(id);
}

void DBusMenuImporter::slotItemActivationRequested(int id, uint /*timestamp*/)
{
    QAction *action = d->m_actionForId.value(id);
    DMRETURN_IF_FAIL(action);
    actionActivationRequested(action);
}

void DBusMenuImporter::slotGetLayoutFinished(QDBusPendingCallWatcher *watcher)
{
    int parentId = watcher->property(DBUSMENU_PROPERTY_ID).toInt();
    watcher->deleteLater();

    // Priming must wait until the whole tree has been preloaded; otherwise
    // every submenu still looks empty and we would announce static menus.
    struct PendingRefreshGuard {
        DBusMenuImporterPrivate *d;
        DBusMenuImporter *q;
        ~PendingRefreshGuard()
        {
            if (--d->m_pendingRefreshes == 0) {
                d->primeDynamicMenus(q);
            }
        }
    } guard{d, this};

    const DBusMenuImporterPrivate::RefreshTarget target = d->m_refreshTargets.take(watcher);
    QMenu *menu = target.action ? target.action->menu() : target.rootMenu.data();

    QDBusPendingReply<uint, DBusMenuLayoutItem> reply = *watcher;
    if (!reply.isValid()) {
        qDebug(DBUSMENUQT) << reply.error().message();
        if (menu) {
            Q_EMIT menuUpdated(menu);
        }
        return;
    }

#ifdef BENCHMARK
    DMDEBUG << "- items received:" << sChrono.elapsed() << "ms";
#endif
    DBusMenuLayoutItem rootItem = reply.argumentAt<1>();

    if (!menu) {
        qDebug(DBUSMENUQT) << "No menu for id" << parentId;
        return;
    }

    // Firefox renumbers the whole menu tree whenever it builds a lazy popup.
    // Keep the existing QAction/QMenu objects and re-key them to the new ids:
    // deleting the action that owns the open popup (or an ancestor of it)
    // makes the entire menu chain disappear.
    // QMenu keeps internal actions as direct children (its own menu action,
    // for example). They are not imported items and must never be deleted.
    const QAction *ownMenuAction = menu->menuAction();
    QList<QAction *> currentActions;
    QSet<QAction *> seenActions;
    const auto rememberAction = [&](QAction *action) {
        if (!action || action == ownMenuAction || action->menu() == menu || seenActions.contains(action)) {
            return;
        }
        // QMenu creates its own default menu action as a direct QAction child.
        // When the menu is used as a submenu, menuAction() is overridden by
        // the action that owns the submenu, so the default action is not
        // filtered by the ownMenuAction check above. Never treat it (or any
        // other internal child) as an imported action: deleting it leaves
        // QMenuPrivate::defaultMenuAction dangling and crashes the next
        // setMenu() call.
        if (!action->property(DBUSMENU_PROPERTY_ID).isValid()) {
            return;
        }
        seenActions.insert(action);
        currentActions << action;
    };
    for (QAction *action : menu->actions()) {
        rememberAction(action);
    }
    // QuickBar's FullView proxy moves a menu's actions into a proxy QMenu
    // while their QObject parent stays this menu, so look at direct children
    // too. Otherwise a renumbered tree would leave the proxy with stale ids.
    const auto directChildren = menu->findChildren<QAction *>(QString(), Qt::FindDirectChildrenOnly);
    for (QAction *action : directChildren) {
        rememberAction(action);
    }

    QSet<int> newDBusMenuItemIds;
    newDBusMenuItemIds.reserve(rootItem.children.count());
    for (const DBusMenuLayoutItem &item : std::as_const(rootItem.children)) {
        newDBusMenuItemIds << item.id;
    }

    QList<QAction *> reusableActions;
    for (QAction *action : std::as_const(currentActions)) {
        const int id = action->property(DBUSMENU_PROPERTY_ID).toInt();
        if (newDBusMenuItemIds.contains(id)) {
            continue;
        }
        if (action->property(DBUSMENU_PROPERTY_PENDING_REMOVAL).toBool() && !DBusMenuImporterPrivate::actionIsVisible(action)) {
            // An earlier refresh could not delete it because the user was
            // looking at it. The popup is gone now, so it is safe to drop.
            menu->removeAction(action);
            action->deleteLater();
            if (action->menu()) {
                action->menu()->deleteLater();
            }
            if (d->m_actionForId.value(id) == action) {
                d->m_actionForId.remove(id);
            }
            continue;
        }
        reusableActions << action;
    }

    // insert or update new actions into our menu
    QList<QAction *> orderedActions;
    orderedActions.reserve(rootItem.children.count());
    for (const DBusMenuLayoutItem &dbusMenuItem : std::as_const(rootItem.children)) {
        // Only trust the id map for actions that actually belong to this
        // menu: after a renumbering an id may still be mapped to an action
        // from a different menu.
        QAction *action = nullptr;
        const auto it = d->m_actionForId.constFind(dbusMenuItem.id);
        if (it != d->m_actionForId.constEnd() && seenActions.contains(*it)) {
            action = *it;
        }
        if (!action) {
            // The id is new. Prefer re-keying an action from the previous
            // layout over creating a new one.
            action = DBusMenuImporterPrivate::takeReusableAction(reusableActions, dbusMenuItem);
            if (action) {
                const int previousId = action->property(DBUSMENU_PROPERTY_ID).toInt();
                if (d->m_actionForId.value(previousId) == action) {
                    d->m_actionForId.remove(previousId);
                }
                action->setProperty(DBUSMENU_PROPERTY_ID, dbusMenuItem.id);
                d->m_actionForId.insert(dbusMenuItem.id, action);
                action->setProperty(DBUSMENU_PROPERTY_PENDING_REMOVAL, false);
            }
        }

        if (!action) {
            action = d->createAction(dbusMenuItem.id, dbusMenuItem.properties, menu);
            d->m_actionForId.insert(dbusMenuItem.id, action);

            connect(action, &QObject::destroyed, this, [this, action]() {
                // The action may have been re-keyed since it was created, so
                // remove whichever id currently points at it.
                for (auto it = d->m_actionForId.begin(); it != d->m_actionForId.end();) {
                    if (it.value() == action) {
                        it = d->m_actionForId.erase(it);
                    } else {
                        ++it;
                    }
                }
            });

            connect(action, &QAction::triggered, this, [this, action]() {
                // Read the id at trigger time: the exporter may have
                // renumbered the item after the action was created.
                actionActivated(action->property(DBUSMENU_PROPERTY_ID).toInt());
            });

            if (QMenu *menuAction = action->menu()) {
                connect(menuAction, &QMenu::aboutToShow, this, &DBusMenuImporter::slotMenuAboutToShow, Qt::UniqueConnection);
            }
            connect(menu, &QMenu::aboutToHide, this, &DBusMenuImporter::slotMenuAboutToHide, Qt::UniqueConnection);

            menu->addAction(action);
        } else {
            QStringList filteredKeys = dbusMenuItem.properties.keys();
            filteredKeys.removeOne(QStringLiteral("type"));
            filteredKeys.removeOne(QStringLiteral("toggle-type"));
            filteredKeys.removeOne(QStringLiteral("children-display"));
            d->updateAction(action, dbusMenuItem.properties, filteredKeys);
        }
        orderedActions << action;
    }

    // Insert new entries in the exporter's order without moving existing
    // ones: removing an action that owns an open popup closes that popup.
    QAction *previous = nullptr;
    for (QAction *wanted : std::as_const(orderedActions)) {
        const auto actions = menu->actions();
        if (!actions.contains(wanted)) {
            const int previousIndex = previous ? actions.indexOf(previous) : -1;
            QAction *before = nullptr;
            if (previousIndex >= 0 && previousIndex + 1 < actions.size()) {
                before = actions.at(previousIndex + 1);
            }
            menu->insertAction(before, wanted);
        }
        previous = wanted;
    }

    for (QAction *action : std::as_const(reusableActions)) {
        const int id = action->property(DBUSMENU_PROPERTY_ID).toInt();
        if (d->m_actionForId.value(id) == action) {
            d->m_actionForId.remove(id);
        }
        if (DBusMenuImporterPrivate::actionIsVisible(action)) {
            // Never destroy the action behind an open popup. Hide it and let
            // a later refresh delete it once the popup has closed.
            action->setVisible(false);
            action->setProperty(DBUSMENU_PROPERTY_PENDING_REMOVAL, true);
        } else {
            menu->removeAction(action);
            action->deleteLater();
            if (action->menu()) {
                action->menu()->deleteLater();
            }
        }
    }

    d->rebuildRadioGroups(menu);
    Q_EMIT menuUpdated(menu);

    if (!d->m_announcesMenus) {
        // Firefox-family apps (Zotero) expose their whole menu tree through
        // GetLayout, but rebuild every item id on AboutToShow. Preload nested
        // submenus recursively so deeper popups are already populated when
        // the user reaches them. `orderedActions` also covers actions that
        // QuickBar's proxy moved out of `menu` while keeping their parent.
        for (QAction *action : std::as_const(orderedActions)) {
            if (action->menu()) {
                d->refresh(action->property(DBUSMENU_PROPERTY_ID).toInt());
            }
        }
    }
}

void DBusMenuImporter::actionActivated(int id)
{
    sendClickedEvent(id);
}

void DBusMenuImporter::sendClickedEvent(int id)
{
    d->sendEvent(id, QStringLiteral("clicked"));
}

void DBusMenuImporter::updateMenu()
{
    updateMenu(DBusMenuImporter::menu());
}

void DBusMenuImporter::updateMenu(QMenu *menu)
{
    Q_ASSERT(menu);

    QAction *action = menu->menuAction();
    Q_ASSERT(action);

    int id = action->property(DBUSMENU_PROPERTY_ID).toInt();

    if (!d->m_announcesMenus) {
        // Firefox-family exporters rebuild every item id on AboutToShow, so an
        // announced preload invalidates the very menu it is trying to fill.
        // Fetching the layout directly keeps the ids stable.
        d->refresh(id);
        return;
    }

    auto call = d->m_interface->AboutToShow(id);
    auto *watcher = new QDBusPendingCallWatcher(call, this);
    watcher->setProperty(DBUSMENU_PROPERTY_ID, id);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, &DBusMenuImporter::slotAboutToShowDBusCallFinished);

    // Firefox deliberately ignores "aboutToShow" whereas Qt ignores" opened", so we'll just send both all the time...
    d->sendEvent(id, QStringLiteral("opened"));
}

void DBusMenuImporter::setAnnouncesMenus(bool announces)
{
    d->m_announcesMenus = announces;
}

void DBusMenuImporter::setPrimesDynamicMenus(bool primes)
{
    d->m_primesDynamicMenus = primes;
}

void DBusMenuImporter::slotAboutToShowDBusCallFinished(QDBusPendingCallWatcher *watcher)
{
    int id = watcher->property(DBUSMENU_PROPERTY_ID).toInt();
    watcher->deleteLater();

    QMenu *menu = d->menuForId(id);
    if (!menu) {
        return;
    }

    QDBusPendingReply<bool> reply = *watcher;
    if (reply.isError()) {
        qDebug(DBUSMENUQT) << "Call to AboutToShow() failed:" << reply.error().message();
        Q_EMIT menuUpdated(menu);
        return;
    }
    // Note, this isn't used by Qt's QPT - but we get a LayoutChanged emitted before
    // this returns, which equates to the same thing
    bool needRefresh = reply.argumentAt<0>();

    if (needRefresh || menu->actions().isEmpty()) {
        d->m_idsRefreshedByAboutToShow << id;
        d->refresh(id);
    } else if (menu) {
        Q_EMIT menuUpdated(menu);
    }
}

void DBusMenuImporter::slotMenuAboutToHide()
{
    auto *menu = qobject_cast<QMenu *>(sender());
    Q_ASSERT(menu);

    QAction *action = menu->menuAction();
    Q_ASSERT(action);

    int id = action->property(DBUSMENU_PROPERTY_ID).toInt();
    d->sendEvent(id, QStringLiteral("closed"));
}

void DBusMenuImporter::slotMenuAboutToShow()
{
    auto *menu = qobject_cast<QMenu *>(sender());
    Q_ASSERT(menu);

    if (!d->m_announcesMenus) {
        // The user is actually opening this menu: let Firefox run its
        // popupshowing handlers (dynamic submenus) but skip AboutToShow,
        // which would rebuild every item id underneath the open popup. The
        // preloaded layout stays valid; any change the app makes while
        // showing arrives through LayoutUpdated and is refreshed there.
        QAction *action = menu->menuAction();
        Q_ASSERT(action);
        const int id = action->property(DBUSMENU_PROPERTY_ID).toInt();
        d->sendEvent(id, QStringLiteral("opened"));
        return;
    }

    updateMenu(menu);
}

QMenu *DBusMenuImporter::createMenu(QWidget *parent)
{
    return new QMenu(parent);
}

QIcon DBusMenuImporter::iconForName(const QString &name)
{
    return QIcon::fromTheme(name);
}

#include "moc_dbusmenuimporter.cpp"
