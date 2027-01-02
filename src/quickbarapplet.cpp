/*
    SPDX-FileCopyrightText: 2016 Kai Uwe Broulik <kde@privat.broulik.de>
    SPDX-FileCopyrightText: 2026 QuickBar contributors

    SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#include "quickbarapplet.h"
#include "appmenumodel.h"

#include <QAction>
#include <QDBusConnection>
#include <QDebug>
#include <QDBusConnectionInterface>
#include <QDBusServiceWatcher>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QProxyStyle>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScreen>
#include <QStyle>
#include <QStyleOptionMenuItem>
#include <QTimer>
#include <QTimerEvent>
#include <QWheelEvent>
#include <QWidgetAction>
#include <QWindow>
#include <QtWidgets/private/qmenu_p.h>
#include <KConfigGroup>

#include <Plasma/Containment>

class MenuClampStyle : public QProxyStyle
{
public:
    int maxMenuWidth = 600;

    explicit MenuClampStyle(QStyle *baseStyle = nullptr)
        : QProxyStyle(baseStyle)
    {
    }

    QSize sizeFromContents(ContentsType type, const QStyleOption *opt,
                           const QSize &contentsSize, const QWidget *widget) const override
    {
        QSize sz = QProxyStyle::sizeFromContents(type, opt, contentsSize, widget);
        if (type == CT_MenuItem) {
            int reservedShortcut = 0;
            if (const auto *m = qstyleoption_cast<const QStyleOptionMenuItem *>(opt)) {
                reservedShortcut = m->reservedShortcutWidth;
            }
            const int maxItemWidth = maxMenuWidth - reservedShortcut - 24;
            if (maxItemWidth > 50) {
                sz.setWidth(qMin(sz.width(), maxItemWidth));
            }
        }
        return sz;
    }

    void drawControl(ControlElement element, const QStyleOption *opt,
                     QPainter *p, const QWidget *widget) const override
    {
        if (element == CE_MenuItem) {
            if (const auto *menuItem = qstyleoption_cast<const QStyleOptionMenuItem *>(opt)) {
                QStyleOptionMenuItem copy = *menuItem;
                const int reservedRight = (copy.reservedShortcutWidth > 0 ? copy.reservedShortcutWidth + 16 : 0)
                                        + (copy.menuItemType == QStyleOptionMenuItem::SubMenu ? 16 : 0);
                const int reservedLeft = copy.maxIconWidth > 0 ? copy.maxIconWidth + 12 : 8;
                const int maxTextWidth = copy.rect.width() - reservedLeft - reservedRight - 16;

                QString text = copy.text;
                const int tabIndex = text.indexOf(QLatin1Char('\t'));
                if (tabIndex != -1) {
                    QString label = text.left(tabIndex);
                    const QString shortcut = text.mid(tabIndex);
                    if (maxTextWidth > 40 && copy.fontMetrics.horizontalAdvance(label) > maxTextWidth) {
                        label = copy.fontMetrics.elidedText(label, Qt::ElideRight, maxTextWidth);
                    }
                    copy.text = label + shortcut;
                } else {
                    if (maxTextWidth > 40 && copy.fontMetrics.horizontalAdvance(text) > maxTextWidth) {
                        copy.text = copy.fontMetrics.elidedText(text, Qt::ElideRight, maxTextWidth);
                    }
                }
                QProxyStyle::drawControl(element, &copy, p, widget);
                return;
            }
        }
        QProxyStyle::drawControl(element, opt, p, widget);
    }
};

QSet<QuickBarApplet *> QuickBarApplet::s_activeApplets;
QPointer<QDBusServiceWatcher> QuickBarApplet::s_serviceWatcher;

namespace
{
// Property libdbusmenuqt sets on every action it imports. A menu whose menu
// action carries it is owned by the DBusMenu importer and expects
// aboutToShow() to announce the menu to the application.
constexpr auto DBusMenuIdProperty = "_dbusmenu_id";

QString viewService()
{
    return QStringLiteral("org.kde.kappmenuview");
}
}

void QuickBarApplet::registerService()
{
    auto bus = QDBusConnection::sessionBus();
    if (!bus.isConnected() || !bus.interface()) {
        return;
    }
    if (!bus.interface()->isServiceRegistered(viewService())) {
        bus.interface()->registerService(viewService(),
                                         QDBusConnectionInterface::QueueService,
                                         QDBusConnectionInterface::DontAllowReplacement);
    }
}

void QuickBarApplet::unregisterService()
{
    auto bus = QDBusConnection::sessionBus();
    if (!bus.isConnected() || !bus.interface()) {
        return;
    }
    if (bus.interface()->isServiceRegistered(viewService())) {
        bus.interface()->unregisterService(viewService());
    }
}

void QuickBarApplet::ensureServiceRegistered()
{
    if (!s_activeApplets.isEmpty()) {
        registerService();
    }
}

void QuickBarApplet::onAppletCreated(QuickBarApplet *applet)
{
    s_activeApplets.insert(applet);
    registerService();

    if (!s_serviceWatcher) {
        s_serviceWatcher = new QDBusServiceWatcher(viewService(),
                                                   QDBusConnection::sessionBus(),
                                                   QDBusServiceWatcher::WatchForUnregistration);
        QObject::connect(s_serviceWatcher.data(), &QDBusServiceWatcher::serviceUnregistered, [](const QString &service) {
            if (service == viewService() && !s_activeApplets.isEmpty()) {
                registerService();
            }
        });
    }
}

void QuickBarApplet::onAppletDestroyed(QuickBarApplet *applet)
{
    s_activeApplets.remove(applet);
    if (s_activeApplets.isEmpty()) {
        unregisterService();
        if (s_serviceWatcher) {
            delete s_serviceWatcher.data();
            s_serviceWatcher = nullptr;
        }
    }
}

void QuickBarApplet::onAppletDestroyedChanged(QuickBarApplet *applet, bool destroyed)
{
    if (destroyed) {
        s_activeApplets.remove(applet);
        if (s_activeApplets.isEmpty()) {
            unregisterService();
        }
    } else {
        s_activeApplets.insert(applet);
        registerService();
    }
}

QuickBarApplet::QuickBarApplet(QObject *parent, const KPluginMetaData &data, const QVariantList &args)
    : Plasma::Applet(parent, data, args)
{
    m_menuStyle = std::make_unique<MenuClampStyle>();
    onAppletCreated(this);

    connect(this, &Applet::destroyedChanged, this, [this](bool destroyed) {
        onAppletDestroyedChanged(this, destroyed);
    });

    // The desktop menu mirrors the desktop containment on the widget's
    // screen. Follow containment changes (e.g. the applet being moved
    // into a panel) so it never targets a stale containment.
    connect(this, &Plasma::Applet::containmentChanged, this, [this](Plasma::Containment *containment) {
        if (auto *menuModel = qobject_cast<AppMenuModel *>(m_model)) {
            menuModel->setContainment(containment);
        }
    });
}

QuickBarApplet::~QuickBarApplet()
{
    onAppletDestroyed(this);

    resetMenuState();
    // Only the FullView proxy menu is owned by the applet. A CompactView
    // menu is borrowed from the model and must never be deleted here.
    if (m_ownsCurrentMenu && m_currentMenu) {
        m_currentMenu->removeEventFilter(this);
        delete m_currentMenu.data();
    }
    m_currentMenu.clear();
    m_sourceMenu.clear();
    m_ownsCurrentMenu = false;
}

void QuickBarApplet::restoreStolenActions()
{
    if (!m_ownsCurrentMenu || !m_currentMenu) {
        return;
    }
    QMenu *current = m_currentMenu.data();
    QMenu *source = m_sourceMenu.data();
    const QList<QAction *> actions = current->actions();
    for (QAction *action : actions) {
        current->removeAction(action);
        if (source) {
            source->addAction(action);
        }
    }
    // The source menu's own action is what pointed the source at the proxy.
    // Only clear it when it still targets the proxy: restoring an already
    // hidden proxy must not redirect the proxy's default menu action.
    if (source) {
        if (QAction *sourceAction = source->menuAction()) {
            if (sourceAction->menu() == current) {
                sourceAction->setMenu(source);
            }
        }
    }
}

void QuickBarApplet::resetMenuState()
{
    if (m_currentMenu) {
        unhookSubmenus(m_currentMenu.data());
        m_currentMenu->removeEventFilter(this);
        if (m_currentMenu->isVisible()) {
            m_currentMenu->hide();
        }
        auto d = QMenuPrivate::get(m_currentMenu.data());
        if (d && d->scroll) {
            d->scroll->scrollOffset = 0;
            d->scroll->scrollFlags = QMenuPrivate::QMenuScroller::ScrollNone;
        }
        m_currentMenu->setMaximumWidth(QWIDGETSIZE_MAX);
        m_currentMenu->setMaximumHeight(QWIDGETSIZE_MAX);
        if (!m_ownsCurrentMenu) {
            m_currentMenu->setStyle(nullptr);
        }
    }
    restoreStolenActions();
    setCurrentIndex(-1);
}

void QuickBarApplet::init()
{
    m_maxMenuCells = config().readEntry("maxMenuCells", DefaultMaxMenuCells);
}

QAbstractItemModel *QuickBarApplet::model() const
{
    return m_model;
}

void QuickBarApplet::setModel(QAbstractItemModel *model)
{
    if (m_model != model) {
        // The stolen actions (if any) belong to the old model: give them back
        // before switching, and forget the old model-owned source menu.
        resetMenuState();
        m_sourceMenu.clear();
        if (m_model) {
            disconnect(m_model, nullptr, this, nullptr);
        }
        m_model = model;
        if (m_model) {
            if (auto *menuModel = qobject_cast<AppMenuModel *>(m_model)) {
                menuModel->setContainment(containment());
            }
            connect(m_model, &QAbstractItemModel::modelReset, this, [this] {
                if (m_currentMenu && m_currentMenu->isVisible()) {
                    m_currentMenu->hide();
                }
            });
        }
        Q_EMIT modelChanged();
    }
}

int QuickBarApplet::view() const
{
    return m_viewType;
}

void QuickBarApplet::setView(int type)
{
    if (m_viewType != type) {
        // Switching between the single-button menu and the full menubar must
        // not carry menu state across: the FullView proxy holds actions stolen
        // from one submenu, while CompactView borrows a model-owned menu.
        // Mixing the two corrupts the model and crashes plasmashell.
        resetMenuState();
        if (m_ownsCurrentMenu) {
            // Keep the (now empty) reusable proxy for the next FullView use,
            // but forget the model-owned source menu.
            m_sourceMenu.clear();
        } else {
            // Borrowed model-owned menus: drop without deleting or mutating.
            m_currentMenu.clear();
            m_sourceMenu.clear();
        }
        m_viewType = type;
        Q_EMIT viewChanged();
    }
}

int QuickBarApplet::currentIndex() const
{
    return m_currentIndex;
}

void QuickBarApplet::setCurrentIndex(int currentIndex)
{
    if (m_currentIndex != currentIndex) {
        m_currentIndex = currentIndex;
        Q_EMIT currentIndexChanged();
    }
}

bool QuickBarApplet::hoverOpensMenu() const
{
    return m_hoverOpensMenu;
}

void QuickBarApplet::setHoverOpensMenu(bool hover)
{
    if (m_hoverOpensMenu != hover) {
        m_hoverOpensMenu = hover;
        Q_EMIT hoverOpensMenuChanged();
    }
}

int QuickBarApplet::maxMenuCells() const
{
    return m_maxMenuCells;
}

void QuickBarApplet::setMaxMenuCells(int cells)
{
    if (m_maxMenuCells != cells) {
        m_maxMenuCells = cells;
        Q_EMIT maxMenuCellsChanged();
    }
}

QQuickItem *QuickBarApplet::buttonGrid() const
{
    return m_buttonGrid;
}

void QuickBarApplet::setButtonGrid(QQuickItem *buttonGrid)
{
    if (m_buttonGrid != buttonGrid) {
        m_buttonGrid = buttonGrid;
        Q_EMIT buttonGridChanged();
    }
}

QQuickItem *QuickBarApplet::windowMenuButton() const
{
    return m_windowMenuButton;
}

void QuickBarApplet::setWindowMenuButton(QQuickItem *windowMenuButton)
{
    if (m_windowMenuButton != windowMenuButton) {
        m_windowMenuButton = windowMenuButton;
        Q_EMIT windowMenuButtonChanged();
    }
}

QMenu *QuickBarApplet::createMenu(int idx) const
{
    QMenu *menu = nullptr;

    if (!m_model) {
        return nullptr;
    }

    if (idx == WindowMenuIndex) {
        // The application-name dropdown: the model-owned window menu, opened
        // through the very same trigger() path (steal/borrow, clamping, hover
        // switching, close) as any other top-level menu. While the desktop
        // instead of a window is active, the same dropdown opens the
        // macOS-style system menu.
        if (auto *menuModel = qobject_cast<AppMenuModel *>(m_model)) {
            if (menuModel->hasActiveWindow()) {
                menu = menuModel->windowMenu();
            } else {
                menu = menuModel->systemMenu();
            }
        }
        return menu;
    }

    if (view() == CompactView) {
        if (auto *menuAction = m_model->data(QModelIndex(), AppMenuModel::ActionRole).value<QAction *>()) {
            menu = menuAction->menu();
        }
    } else if (view() == FullView) {
        const QModelIndex index = m_model->index(idx, 0);
        if (auto *action = m_model->data(index, AppMenuModel::ActionRole).value<QAction *>()) {
            menu = action->menu();
        }
    }

    return menu;
}

void QuickBarApplet::onMenuAboutToHide()
{
    if (auto *menuModel = qobject_cast<AppMenuModel *>(m_model)) {
        menuModel->scheduleCustomMenuUpdate();
    }
    if (m_currentMenu) {
        unhookSubmenus(m_currentMenu.data());
        m_currentMenu->removeEventFilter(this);
        auto d = QMenuPrivate::get(m_currentMenu.data());
        if (d && d->scroll) {
            d->scroll->scrollOffset = 0;
            d->scroll->scrollFlags = QMenuPrivate::QMenuScroller::ScrollNone;
        }
        m_currentMenu->setMaximumWidth(QWIDGETSIZE_MAX);
        m_currentMenu->setMaximumHeight(QWIDGETSIZE_MAX);
        if (!m_ownsCurrentMenu) {
            m_currentMenu->setStyle(nullptr);
        }
        if (m_ownsCurrentMenu) {
            restoreStolenActions();
        } else {
            auto menuAction = m_currentMenu->menuAction();
            if (menuAction && m_sourceMenu) {
                menuAction->setMenu(m_sourceMenu);
            }
        }
    }
    setCurrentIndex(-1);
}

int QuickBarApplet::calculateMaxHeightForCells(QMenu *menu, int maxCells) const
{
    if (!menu) {
        return 0;
    }

    menu->ensurePolished();

    int cellHeight = 0;
    for (const QAction *action : menu->actions()) {
        if (!action->isSeparator() && action->isVisible()) {
            const QRect rect = menu->actionGeometry(const_cast<QAction *>(action));
            if (rect.height() > 0) {
                cellHeight = rect.height();
                break;
            }
        }
    }
    if (cellHeight <= 0) {
        cellHeight = menu->fontMetrics().height() + 12;
    }

    int cellsSeen = 0;
    int totalHeight = 0;
    for (const QAction *action : menu->actions()) {
        if (!action->isVisible()) {
            continue;
        }
        const QRect rect = menu->actionGeometry(const_cast<QAction *>(action));
        const int h = rect.height() > 0 ? rect.height() : (action->isSeparator() ? 6 : cellHeight);
        totalHeight += h;
        if (!action->isSeparator()) {
            cellsSeen++;
            if (cellsSeen >= maxCells) {
                break;
            }
        }
    }

    QStyle *style = menu->style();
    const int vmargin = style ? style->pixelMetric(QStyle::PM_MenuVMargin, nullptr, menu) : 2;
    const int fw = style ? style->pixelMetric(QStyle::PM_MenuPanelWidth, nullptr, menu) : 2;
    totalHeight += (vmargin + fw) * 2;

    return totalHeight;
}

int QuickBarApplet::calculateSearchMenuMaxHeight(QMenu *menu) const
{
    if (!menu) {
        return 0;
    }
    menu->ensurePolished();

    int cellHeight = 0;
    int chromeHeight = 0;
    for (const QAction *action : menu->actions()) {
        if (!action->isVisible()) {
            continue;
        }
        const QRect rect = menu->actionGeometry(const_cast<QAction *>(action));
        if (qobject_cast<const QWidgetAction *>(action)) {
            chromeHeight += rect.height() > 0 ? rect.height() : menu->fontMetrics().height() + 12;
        } else if (action->isSeparator()) {
            chromeHeight += rect.height() > 0 ? rect.height() : 6;
        } else if (cellHeight <= 0 && rect.height() > 0) {
            cellHeight = rect.height();
        }
    }
    if (cellHeight <= 0) {
        cellHeight = menu->fontMetrics().height() + 12;
    }

    QStyle *style = menu->style();
    const int vmargin = style ? style->pixelMetric(QStyle::PM_MenuVMargin, nullptr, menu) : 2;
    const int fw = style ? style->pixelMetric(QStyle::PM_MenuPanelWidth, nullptr, menu) : 2;
    return chromeHeight + m_maxMenuCells * cellHeight + (vmargin + fw) * 2;
}

int QuickBarApplet::totalContentHeight(QMenu *menu) const
{
    if (!menu) {
        return 0;
    }
    auto d = QMenuPrivate::get(menu);
    if (!d || d->actionRects.isEmpty()) {
        return menu->sizeHint().height();
    }
    int total = 0;
    for (const QRect &r : d->actionRects) {
        total += r.height();
    }
    QStyle *style = menu->style();
    const int vmargin = style ? style->pixelMetric(QStyle::PM_MenuVMargin, nullptr, menu) : 2;
    const int fw = style ? style->pixelMetric(QStyle::PM_MenuPanelWidth, nullptr, menu) : 2;
    return total + (vmargin + fw) * 2;
}

bool QuickBarApplet::handleMenuWheel(QMenu *menu, QWheelEvent *e)
{
    if (!menu) {
        return false;
    }

    auto d = QMenuPrivate::get(menu);
    if (!d) {
        return false;
    }

    if (!d->scroll) {
        d->scroll = new QMenuPrivate::QMenuScroller;
    }

    const int totalHeight = totalContentHeight(menu);
    const int visibleHeight = menu->height();

    int deltaY = e->pixelDelta().y();
    if (deltaY == 0) {
        deltaY = e->angleDelta().y();
    }

    if (totalHeight > visibleHeight && deltaY != 0) {
        int cellHeight = 29;
        for (const QRect &r : d->actionRects) {
            if (!r.isNull() && r.height() > 0) {
                cellHeight = r.height();
                break;
            }
        }

        int step = 0;
        if (e->pixelDelta().y() != 0) {
            step = e->pixelDelta().y();
        } else {
            step = (e->angleDelta().y() / 120) * cellHeight * 3;
            if (step == 0) {
                step = e->angleDelta().y() > 0 ? cellHeight : -cellHeight;
            }
        }

        const int minOffset = visibleHeight - totalHeight;
        const int oldOffset = d->scroll->scrollOffset;
        const int newOffset = qBound(minOffset, oldOffset + step, 0);
        const int shift = newOffset - oldOffset;

        if (shift != 0) {
            for (int i = 0; i < d->actionRects.size(); ++i) {
                d->actionRects[i].moveTop(d->actionRects[i].top() + shift);
                if (i < d->actions.size()) {
                    if (QWidget *w = d->widgetItems.value(d->actions.at(i))) {
                        w->setGeometry(d->actionRects[i]);
                    }
                }
            }
            d->scroll->scrollOffset = newOffset;
            uint newFlags = QMenuPrivate::QMenuScroller::ScrollNone;
            if (newOffset < 0) {
                newFlags |= QMenuPrivate::QMenuScroller::ScrollUp;
            }
            if (newOffset > minOffset) {
                newFlags |= QMenuPrivate::QMenuScroller::ScrollDown;
            }
            d->scroll->scrollFlags = newFlags;
            menu->update();
        }
    }

    e->accept();
    return true;
}

void QuickBarApplet::clampActionRects(QMenu *menu) const
{
    if (!menu) {
        return;
    }
    auto d = QMenuPrivate::get(menu);
    if (!d) {
        return;
    }
    QStyle *style = menu->style();
    const int fw = style ? style->pixelMetric(QStyle::PM_MenuPanelWidth, nullptr, menu) : 2;
    const int hmargin = style ? style->pixelMetric(QStyle::PM_MenuHMargin, nullptr, menu) : 2;
    const int maxInnerWidth = menu->width() - (fw + hmargin) * 2;
    for (int i = 0; i < d->actionRects.size(); ++i) {
        if (d->actionRects[i].width() > maxInnerWidth) {
            d->actionRects[i].setWidth(maxInnerWidth);
            if (i < d->actions.size()) {
                if (QWidget *w = d->widgetItems.value(d->actions.at(i))) {
                    w->setGeometry(d->actionRects[i]);
                }
            }
        }
    }
}

void QuickBarApplet::clampSubmenu(QMenu *sub)
{
    if (!sub) {
        return;
    }
    if (m_menuStyle) {
        sub->setStyle(m_menuStyle.get());
    }
    QScreen *screen = nullptr;
    if (m_buttonGrid && m_buttonGrid->window() && m_buttonGrid->window()->screen()) {
        screen = m_buttonGrid->window()->screen();
    } else {
        screen = QGuiApplication::primaryScreen();
    }
    const QRect geo = screen ? screen->availableVirtualGeometry() : QRect(0, 0, 1920, 1080);
    const int clampedWidth = qBound(200, MaxMenuWidthPx, geo.width() - 40);
    sub->setMaximumWidth(clampedWidth);

    int clampedHeight = geo.height() - 40;
    if (m_maxMenuCells > 0 && !sub->property(AppMenuModel::SearchMenuProperty).toBool()) {
        const int cellsHeight = calculateMaxHeightForCells(sub, m_maxMenuCells);
        clampedHeight = qMin(cellsHeight, geo.height() - 40);
    }
    if (clampedHeight > 0) {
        sub->setMaximumHeight(clampedHeight);
    }
    sub->adjustSize();

    auto d = QMenuPrivate::get(sub);
    if (d) {
        if (!d->scroll) {
            d->scroll = new QMenuPrivate::QMenuScroller;
        }
        d->scroll->scrollOffset = 0;
        if (totalContentHeight(sub) > sub->height()) {
            d->scroll->scrollFlags = QMenuPrivate::QMenuScroller::ScrollDown;
        } else {
            d->scroll->scrollFlags = QMenuPrivate::QMenuScroller::ScrollNone;
        }
    }
    clampActionRects(sub);
    hookSubmenus(sub);
}

void QuickBarApplet::onSubmenuAboutToShow()
{
    if (auto *sub = qobject_cast<QMenu *>(sender())) {
        clampSubmenu(sub);
    }
}

void QuickBarApplet::onSubmenuAboutToHide()
{
    if (auto *sub = qobject_cast<QMenu *>(sender())) {
        auto d = QMenuPrivate::get(sub);
        if (d && d->scroll) {
            d->scroll->scrollOffset = 0;
            d->scroll->scrollFlags = QMenuPrivate::QMenuScroller::ScrollNone;
        }
        sub->setMaximumWidth(QWIDGETSIZE_MAX);
        sub->setMaximumHeight(QWIDGETSIZE_MAX);
        sub->setStyle(nullptr);
    }
}

void QuickBarApplet::unhookSubmenus(QMenu *menu)
{
    if (!menu) {
        return;
    }
    for (QAction *action : menu->actions()) {
        if (QMenu *sub = action->menu()) {
            sub->removeEventFilter(this);
            disconnect(sub, &QMenu::aboutToShow, this, &QuickBarApplet::onSubmenuAboutToShow);
            disconnect(sub, &QMenu::aboutToHide, this, &QuickBarApplet::onSubmenuAboutToHide);
            auto d = QMenuPrivate::get(sub);
            if (d && d->scroll) {
                d->scroll->scrollOffset = 0;
                d->scroll->scrollFlags = QMenuPrivate::QMenuScroller::ScrollNone;
            }
            sub->setMaximumWidth(QWIDGETSIZE_MAX);
            sub->setMaximumHeight(QWIDGETSIZE_MAX);
            sub->setStyle(nullptr);
            unhookSubmenus(sub);
        }
    }
}

void QuickBarApplet::hookSubmenus(QMenu *menu)
{
    if (!menu) {
        return;
    }
    for (QAction *action : menu->actions()) {
        if (action->toolTip().isEmpty()) {
            action->setToolTip(action->text());
        }
        if (QMenu *sub = action->menu()) {
            sub->removeEventFilter(this);
            sub->installEventFilter(this);
            connect(sub, &QMenu::aboutToShow, this, &QuickBarApplet::onSubmenuAboutToShow, Qt::UniqueConnection);
            connect(sub, &QMenu::aboutToHide, this, &QuickBarApplet::onSubmenuAboutToHide, Qt::UniqueConnection);
            hookSubmenus(sub);
        }
    }
}

Qt::Edges edgeFromLocation(Plasma::Types::Location location)
{
    switch (location) {
    case Plasma::Types::TopEdge:
        return Qt::TopEdge;
    case Plasma::Types::BottomEdge:
        return Qt::BottomEdge;
    case Plasma::Types::LeftEdge:
        return Qt::LeftEdge;
    case Plasma::Types::RightEdge:
        return Qt::RightEdge;
    case Plasma::Types::Floating:
    case Plasma::Types::Desktop:
    case Plasma::Types::FullScreen:
        break;
    }
    return {};
}

void QuickBarApplet::trigger(QQuickItem *ctx, int idx)
{
    if (m_currentIndex == idx) {
        return;
    }

    if (!ctx || !ctx->window() || !ctx->window()->screen()) {
        return;
    }

    QMenu *actionMenu = createMenu(idx);
    if (actionMenu) {
        const bool isSearchMenu = actionMenu->property(AppMenuModel::SearchMenuProperty).toBool();
        const bool isProviderMenu = actionMenu->property("quickbarProviderMenu").toBool();
        // this is a workaround where Qt will fail to realize a mouse has been released
        // this happens if a window which does not accept focus spawns a new window that takes focus and X grab
        // whilst the mouse is depressed
        // https://bugreports.qt.io/browse/QTBUG-59044
        // this causes the next click to go missing

        // by releasing manually we avoid that situation
        auto ungrabMouseHack = [ctx]() {
            if (ctx && ctx->window() && ctx->window()->mouseGrabberItem()) {
                // FIXME event forge thing enters press and hold move mode :/
                ctx->window()->mouseGrabberItem()->ungrabMouse();
            }
        };

        // Provider menus (e.g. Unity GMenu fallback) are owned by the model.
        // Borrow them directly: stealing their actions into the FullView proxy
        // breaks QAction triggering for top-level items.
        if (view() == FullView && !isSearchMenu && !isProviderMenu) {
            if (!m_currentMenu || !m_ownsCurrentMenu) {
                // Fresh state or returning from CompactView/the borrowed
                // search menu, whose pointers must never be reused as the
                // proxy. Close the borrowed popup (it is model-owned and must
                // not be deleted) and allocate our own reusable menu.
                if (m_currentMenu) {
                    m_currentMenu->removeEventFilter(this);
                    if (m_currentMenu->isVisible()) {
                        m_currentMenu->hide();
                    }
                }
                m_currentMenu.clear();
                m_sourceMenu.clear();
                // Keep the proxy out of the model-owned menu tree. Its source
                // submenu is reparented out of the old root when the active app
                // changes; parenting the proxy to that root would either let
                // the deferred root deletion destroy it or make the model
                // reparent the proxy itself (breaking QWidget state).
                m_currentMenu = new QMenu(nullptr);
                if (m_menuStyle) {
                    m_currentMenu->setStyle(m_menuStyle.get());
                }
                m_ownsCurrentMenu = true;
                connect(m_currentMenu, &QMenu::aboutToHide, this, &QuickBarApplet::onMenuAboutToHide, Qt::UniqueConnection);
            } else if (m_sourceMenu != actionMenu) {
                unhookSubmenus(m_currentMenu.data());
                m_currentMenu->setMaximumWidth(QWIDGETSIZE_MAX);
                m_currentMenu->setMaximumHeight(QWIDGETSIZE_MAX);
                auto d = QMenuPrivate::get(m_currentMenu.data());
                if (d && d->scroll) {
                    d->scroll->scrollOffset = 0;
                    d->scroll->scrollFlags = QMenuPrivate::QMenuScroller::ScrollNone;
                }
                restoreStolenActions();
            }
            m_sourceMenu = actionMenu;
            auto menuAction = m_sourceMenu->menuAction();
            const bool importedMenu = menuAction && menuAction->property(DBusMenuIdProperty).isValid();
            for (QAction *action : m_sourceMenu->actions()) {
                m_sourceMenu->removeAction(action);
                m_currentMenu->addAction(action);
            }
            if (menuAction) {
                if (importedMenu) {
                    // The proxy is about to replace the action's menu, so the
                    // imported source menu never receives aboutToShow().
                    // Announce it now, while QMenu::menuAction() still is the
                    // imported action (Firefox builds bookmark, history and
                    // container-tab popups from the "opened" event it sends).
                    Q_EMIT m_sourceMenu->aboutToShow();
                }
                menuAction->setMenu(m_currentMenu);
            }
        } else {
            // CompactView borrows the model-owned menu directly. The search
            // menu is also borrowed in FullView: its results are inserted
            // into it while it is visible, so proxying it would leave them in
            // the hidden source menu. If a FullView proxy still holds stolen
            // actions, return them back to the model first — otherwise the
            // source submenu is left empty and the next FullView use reads
            // freed/corrupted state and crashes.

            // Each borrowed menu is its own popup window. Close the previous
            // one before showing the next: two stacked popups cannot both
            // hold the Wayland grab, so the new menu ends up unresponsive and
            // the old one stays on screen next to it.
            if (!m_ownsCurrentMenu && m_currentMenu && m_currentMenu != actionMenu && m_currentMenu->isVisible()) {
                m_currentMenu->hide();
            }

            restoreStolenActions();
            if (m_ownsCurrentMenu && m_currentMenu) {
                QMenu *proxy = m_currentMenu.data();
                proxy->removeEventFilter(this);
                // trigger() can run from a mouse event that is being delivered
                // to this very popup (e.g. the pointer leaves an open menu and
                // hovers the search entry). Destroying it synchronously frees
                // the widget under Qt's event filters and crashes plasmashell
                // in QCoreApplicationPrivate::sendThroughObjectEventFilters().
                // Hide it now so the borrowed menu can take over the popup
                // grab, then delete it once the event dispatch has unwound.
                proxy->disconnect(this);
                if (proxy->isVisible()) {
                    proxy->hide();
                }
                proxy->deleteLater();
            }
            m_currentMenu.clear();
            m_currentMenu = actionMenu;
            if (m_menuStyle) {
                m_currentMenu->setStyle(m_menuStyle.get());
            }
            m_sourceMenu = actionMenu;
            m_ownsCurrentMenu = false;
            // Borrowed menus can be dismissed by the user (click elsewhere,
            // Escape, compositor popup_done) without QuickBar knowing. Track
            // it like the FullView proxy so currentIndex is reset and the
            // same bar button can open the menu again.
            connect(m_currentMenu, &QMenu::aboutToHide, this, &QuickBarApplet::onMenuAboutToHide, Qt::UniqueConnection);
        }

        QTimer::singleShot(0, ctx, ungrabMouseHack);
        // end workaround

        const auto &geo = ctx->window()->screen()->availableVirtualGeometry();

        QPoint pos = ctx->window()->mapToGlobal(ctx->mapToScene(QPointF()).toPoint());

        const Qt::Edges edges = edgeFromLocation(location());
        m_currentMenu->setProperty("_breeze_menu_seamless_edges", QVariant::fromValue(edges));

        if (location() == Plasma::Types::TopEdge) {
            pos.setY(pos.y() + ctx->height());
        }

        const int clampedWidth = qBound(200, MaxMenuWidthPx, geo.width() - 40);
        if (m_menuStyle) {
            m_menuStyle->maxMenuWidth = clampedWidth;
        }
        m_currentMenu->setMaximumWidth(clampedWidth);

        int screenMaxHeight = geo.height() - 20;
        if (location() == Plasma::Types::TopEdge) {
            screenMaxHeight = geo.y() + geo.height() - pos.y() - 10;
        } else if (location() == Plasma::Types::BottomEdge) {
            screenMaxHeight = pos.y() - geo.y() - 10;
        }
        const int clampedHeight = (!isSearchMenu && m_maxMenuCells > 0)
            ? qMin(calculateMaxHeightForCells(m_currentMenu.data(), m_maxMenuCells), screenMaxHeight)
            : screenMaxHeight;
        if (clampedHeight > 0) {
            m_currentMenu->setMaximumHeight(clampedHeight);
        }

        for (QAction *action : m_currentMenu->actions()) {
            if (action->toolTip().isEmpty()) {
                action->setToolTip(action->text());
            }
        }

        m_currentMenu->adjustSize();

        const int maxX = qMax(geo.x(), geo.x() + geo.width() - m_currentMenu->width());
        const int maxY = qMax(geo.y(), geo.y() + geo.height() - m_currentMenu->height());
        pos = QPoint(qBound(geo.x(), pos.x(), maxX),
                     qBound(geo.y(), pos.y(), maxY));

        auto d = QMenuPrivate::get(m_currentMenu.data());
        if (d && !d->scroll) {
            d->scroll = new QMenuPrivate::QMenuScroller;
        }

        if (view() == FullView && !isSearchMenu) {
            m_currentMenu->removeEventFilter(this);
            m_currentMenu->installEventFilter(this);
            m_currentMenu->winId(); // create window handle
            m_currentMenu->windowHandle()->setTransientParent(ctx->window());
            m_currentMenu->popup(pos);

            auto d = QMenuPrivate::get(m_currentMenu.data());
            if (d) {
                d->scroll->scrollOffset = 0;
                if (totalContentHeight(m_currentMenu.data()) > m_currentMenu->height()) {
                    d->scroll->scrollFlags = QMenuPrivate::QMenuScroller::ScrollDown;
                } else {
                    d->scroll->scrollFlags = QMenuPrivate::QMenuScroller::ScrollNone;
                }
            }
            clampActionRects(m_currentMenu.data());
            hookSubmenus(m_currentMenu.data());
        } else if (view() == CompactView || isSearchMenu) {
            if (m_currentMenu->isEmpty()) {
                // don't try to popup an empty menu in case the app gives us one
                return;
            }
            m_currentMenu->removeEventFilter(this);
            m_currentMenu->installEventFilter(this);
            m_currentMenu->winId(); // create window handle
            m_currentMenu->windowHandle()->setTransientParent(ctx->window());
            m_currentMenu->popup(pos);

            auto d = QMenuPrivate::get(m_currentMenu.data());
            if (d) {
                d->scroll->scrollOffset = 0;
                if (totalContentHeight(m_currentMenu.data()) > m_currentMenu->height()) {
                    d->scroll->scrollFlags = QMenuPrivate::QMenuScroller::ScrollDown;
                } else {
                    d->scroll->scrollFlags = QMenuPrivate::QMenuScroller::ScrollNone;
                }
            }
            clampActionRects(m_currentMenu.data());
            hookSubmenus(m_currentMenu.data());
        }

        if (auto *lineEdit = m_currentMenu->findChild<QLineEdit *>()) {
            QTimer::singleShot(0, lineEdit, [lineEdit]() {
                lineEdit->setFocus(Qt::PopupFocusReason);
                lineEdit->selectAll();
            });
        }

        setCurrentIndex(idx);

        // FIXME TODO connect only once
    } else if (m_model) { // is it just an action without a menu?
        if (auto *action = m_model->index(idx, 0).data(AppMenuModel::ActionRole).value<QAction *>()) {
            Q_ASSERT(!action->menu());
            action->trigger();
        }
    }
}

bool QuickBarApplet::eventFilter(QObject *watched, QEvent *event)
{
    auto *menu = qobject_cast<QMenu *>(watched);
    if (!menu) {
        return false;
    }

    if (event->type() == QEvent::Paint || event->type() == QEvent::LayoutRequest || event->type() == QEvent::Show) {
        clampActionRects(menu);
        if (event->type() == QEvent::Show) {
            if (auto *lineEdit = menu->findChild<QLineEdit *>()) {
                QTimer::singleShot(0, lineEdit, [lineEdit]() {
                    lineEdit->setFocus(Qt::PopupFocusReason);
                    lineEdit->selectAll();
                });
            }
        }
    }

    // The search dropdown grows as results are typed in. Keep it on screen:
    // QMenu only clamps its position when it is first popped up.
    if (event->type() == QEvent::Resize && menu->property(AppMenuModel::SearchMenuProperty).toBool()) {
        QScreen *screen = menu->screen();
        if (!screen) {
            screen = QGuiApplication::primaryScreen();
        }
        if (m_maxMenuCells > 0) {
            int maxHeight = calculateSearchMenuMaxHeight(menu);
            if (screen) {
                maxHeight = qMin(maxHeight, screen->availableGeometry().height() - 20);
            }
            maxHeight = qMin(maxHeight, menu->maximumHeight());
            if (maxHeight > 0 && menu->maximumHeight() != maxHeight) {
                menu->setMaximumHeight(maxHeight);
            }
        }
        if (screen) {
            const QRect available = screen->availableGeometry();
            QRect geom = menu->geometry();
            if (geom.bottom() > available.bottom()) {
                geom.moveBottom(available.bottom());
            }
            if (geom.top() < available.top()) {
                geom.moveTop(available.top());
            }
            if (geom.right() > available.right()) {
                geom.moveRight(available.right());
            }
            if (geom.left() < available.left()) {
                geom.moveLeft(available.left());
            }
            if (geom.topLeft() != menu->pos()) {
                menu->move(geom.topLeft());
            }
        }
        if (auto d = QMenuPrivate::get(menu); d && d->scroll) {
            d->scroll->scrollOffset = 0;
            d->scroll->scrollFlags = totalContentHeight(menu) > menu->height()
                ? QMenuPrivate::QMenuScroller::ScrollDown
                : QMenuPrivate::QMenuScroller::ScrollNone;
        }
    }

    if (event->type() == QEvent::Wheel) {
        auto *e = static_cast<QWheelEvent *>(event);
        handleMenuWheel(menu, e);
        return true;
    }

    if (event->type() == QEvent::Timer) {
        auto d = QMenuPrivate::get(menu);
        if (d && d->scroll && static_cast<QTimerEvent *>(event)->timerId() == d->scroll->scrollTimer.timerId()) {
            const int totalHeight = totalContentHeight(menu);
            const int visibleHeight = menu->height();
            if (totalHeight > visibleHeight) {
                int cellHeight = 29;
                for (const QRect &r : d->actionRects) {
                    if (!r.isNull() && r.height() > 0) {
                        cellHeight = r.height();
                        break;
                    }
                }
                const int step = (d->scroll->scrollDirection == QMenuPrivate::QMenuScroller::ScrollUp) ? cellHeight : -cellHeight;
                const int minOffset = visibleHeight - totalHeight;
                const int oldOffset = d->scroll->scrollOffset;
                const int newOffset = qBound(minOffset, oldOffset + step, 0);
                const int shift = newOffset - oldOffset;
                if (shift != 0) {
                    for (int i = 0; i < d->actionRects.size(); ++i) {
                        d->actionRects[i].moveTop(d->actionRects[i].top() + shift);
                        if (i < d->actions.size()) {
                            if (QWidget *w = d->widgetItems.value(d->actions.at(i))) {
                                w->setGeometry(d->actionRects[i]);
                            }
                        }
                    }
                    d->scroll->scrollOffset = newOffset;
                    uint newFlags = QMenuPrivate::QMenuScroller::ScrollNone;
                    if (newOffset < 0) {
                        newFlags |= QMenuPrivate::QMenuScroller::ScrollUp;
                    }
                    if (newOffset > minOffset) {
                        newFlags |= QMenuPrivate::QMenuScroller::ScrollDown;
                    }
                    d->scroll->scrollFlags = newFlags;
                    menu->update();
                } else {
                    d->scroll->scrollTimer.stop();
                }
            }
            return true;
        }
    }

    if (menu != m_currentMenu) {
        return false;
    }

    if (event->type() == QEvent::KeyPress) {
        auto *e = static_cast<QKeyEvent *>(event);

        if (auto *lineEdit = menu->findChild<QLineEdit *>()) {
            if (lineEdit->hasFocus()) {
                if (e->key() == Qt::Key_Left || e->key() == Qt::Key_Right) {
                    return false;
                }
            }
        }

        // TODO right to left languages
        if (e->key() == Qt::Key_Left) {
            int desiredIndex = m_currentIndex - 1;
            Q_EMIT requestActivateIndex(desiredIndex);
            return true;
        } else if (e->key() == Qt::Key_Right) {
            if (menu->activeAction() && menu->activeAction()->menu()) {
                return false;
            }

            int desiredIndex = m_currentIndex + 1;
            Q_EMIT requestActivateIndex(desiredIndex);
            return true;
        }

    } else if (event->type() == QEvent::MouseMove) {
        if (!m_hoverOpensMenu) {
            return false;
        }

        auto *e = static_cast<QMouseEvent *>(event);

        // Hovering the application-name button while a dropdown is open
        // switches to its window menu, exactly like hovering another
        // menubar button: plain trigger(), no special handling.
        if (m_windowMenuButton && m_windowMenuButton->isVisible() && m_windowMenuButton->isEnabled()
            && m_windowMenuButton->window()) {
            const QPointF nameWindowPos = m_windowMenuButton->window()->mapFromGlobal(e->globalPosition());
            const QPointF namePos = m_windowMenuButton->mapFromScene(nameWindowPos);
            if (m_windowMenuButton->contains(namePos)) {
                if (m_currentMenu && m_currentMenu->isVisible()) {
                    trigger(m_windowMenuButton, WindowMenuIndex);
                }
                return false;
            }
        }

        if (!m_buttonGrid || !m_buttonGrid->window()) {
            return false;
        }

        // FIXME the panel margin breaks Fitt's law :(
        const QPointF &windowLocalPos = m_buttonGrid->window()->mapFromGlobal(e->globalPosition());
        if (auto *contentItem = m_buttonGrid->parentItem()) {
            if (auto *scroller = contentItem->parentItem()) {
                const QPointF scrollerPos = scroller->mapFromScene(windowLocalPos);
                if (scrollerPos.x() < 0 || scrollerPos.y() < 0 || scrollerPos.x() > scroller->width() || scrollerPos.y() > scroller->height()) {
                    return false;
                }
            }
        }
        const QPointF &buttonGridLocalPos = m_buttonGrid->mapFromScene(windowLocalPos);
        auto *item = m_buttonGrid->childAt(buttonGridLocalPos.x(), buttonGridLocalPos.y());
        if (!item) {
            return false;
        }

        int buttonIndex = -1;
        bool ok = false;
        for (QQuickItem *cur = item; cur && cur != m_buttonGrid; cur = cur->parentItem()) {
            if (cur->property("buttonIndex").isValid()) {
                buttonIndex = cur->property("buttonIndex").toInt(&ok);
                if (ok) {
                    break;
                }
            }
        }
        if (!ok || buttonIndex < 0 || buttonIndex == m_currentIndex) {
            return false;
        }

        Q_EMIT requestActivateIndex(buttonIndex);
    }

    return false;
}

K_PLUGIN_CLASS_WITH_JSON(QuickBarApplet, "metadata.json")

#include "quickbarapplet.moc"
#include "moc_quickbarapplet.cpp"
