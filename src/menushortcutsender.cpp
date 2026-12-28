/*
    SPDX-FileCopyrightText: 2026 QuickBar contributors

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "menushortcutsender.h"

#include <QAction>
#include <QGuiApplication>
#include <QKeyCombination>

#include <array>
#include <cstdint>
#include <cstring>
#include <iterator>

#include <wayland-client.h>

#if QT_CONFIG(wayland)
#include <qguiapplication_platform.h>

#include "wayland-fake-input-client-protocol.h"
#endif

namespace
{
#if QT_CONFIG(wayland)
// Keysyms are XKB keysym values (not Qt key codes). The KWin fake-input
// protocol resolves them against the compositor's current keymap.
constexpr uint32_t keyEscape = 0xff1b;
constexpr uint32_t keyTab = 0xff09;
constexpr uint32_t keyIsoLeftTab = 0xfe20;
constexpr uint32_t keyBackSpace = 0xff08;
constexpr uint32_t keyReturn = 0xff0d;
constexpr uint32_t keyKpEnter = 0xff8d;
constexpr uint32_t keyInsert = 0xff63;
constexpr uint32_t keyDelete = 0xffff;
constexpr uint32_t keyPause = 0xff13;
constexpr uint32_t keyPrint = 0xff61;
constexpr uint32_t keySysReq = 0xff15;
constexpr uint32_t keyClear = 0xff0b;
constexpr uint32_t keyHome = 0xff50;
constexpr uint32_t keyEnd = 0xff57;
constexpr uint32_t keyLeft = 0xff51;
constexpr uint32_t keyUp = 0xff52;
constexpr uint32_t keyRight = 0xff53;
constexpr uint32_t keyDown = 0xff54;
constexpr uint32_t keyPageUp = 0xff55;
constexpr uint32_t keyPageDown = 0xff56;
constexpr uint32_t keyShiftL = 0xffe1;
constexpr uint32_t keyControlL = 0xffe3;
constexpr uint32_t keyCapsLock = 0xffe5;
constexpr uint32_t keyMetaL = 0xffe7;
constexpr uint32_t keyAltL = 0xffe9;
constexpr uint32_t keySuperL = 0xffeb;
constexpr uint32_t keyAltGr = 0xfe03;
constexpr uint32_t keyMenu = 0xff67;
constexpr uint32_t keyHelp = 0xff6a;
constexpr uint32_t keyF1 = 0xffbe;
constexpr uint32_t keyF35 = 0xffe0;

uint32_t keysymForQtKey(Qt::Key key)
{
    if (key >= Qt::Key_A && key <= Qt::Key_Z) {
        // Qt::Key_A..Z are uppercase enum values regardless of whether Shift
        // is part of the shortcut. Send the unshifted keysym and let the
        // modifier presses decide the resulting character.
        return 0x61u + static_cast<uint32_t>(key - Qt::Key_A);
    }
    if (key >= Qt::Key_F1 && key <= Qt::Key_F35) {
        return keyF1 + static_cast<uint32_t>(key - Qt::Key_F1);
    }

    const auto code = static_cast<uint32_t>(key);
    if (code >= 0x20u && code <= 0x7eu) {
        return code;
    }

    switch (key) {
    case Qt::Key_Escape:
        return keyEscape;
    case Qt::Key_Tab:
        return keyTab;
    case Qt::Key_Backtab:
        return keyIsoLeftTab;
    case Qt::Key_Backspace:
        return keyBackSpace;
    case Qt::Key_Return:
        return keyReturn;
    case Qt::Key_Enter:
        return keyKpEnter;
    case Qt::Key_Insert:
        return keyInsert;
    case Qt::Key_Delete:
        return keyDelete;
    case Qt::Key_Pause:
        return keyPause;
    case Qt::Key_Print:
        return keyPrint;
    case Qt::Key_SysReq:
        return keySysReq;
    case Qt::Key_Clear:
        return keyClear;
    case Qt::Key_Home:
        return keyHome;
    case Qt::Key_End:
        return keyEnd;
    case Qt::Key_Left:
        return keyLeft;
    case Qt::Key_Up:
        return keyUp;
    case Qt::Key_Right:
        return keyRight;
    case Qt::Key_Down:
        return keyDown;
    case Qt::Key_PageUp:
        return keyPageUp;
    case Qt::Key_PageDown:
        return keyPageDown;
    case Qt::Key_Shift:
        return keyShiftL;
    case Qt::Key_Control:
        return keyControlL;
    case Qt::Key_Meta:
        return keyMetaL;
    case Qt::Key_Alt:
        return keyAltL;
    case Qt::Key_AltGr:
        return keyAltGr;
    case Qt::Key_CapsLock:
        return keyCapsLock;
    case Qt::Key_Menu:
        return keyMenu;
    case Qt::Key_Help:
        return keyHelp;
    default:
        return 0;
    }
}

struct KWinFakeInputState {
    wl_display *display = nullptr;
    wl_registry *registry = nullptr;
    org_kde_kwin_fake_input *fakeInput = nullptr;
};

KWinFakeInputState &kwinFakeInputState()
{
    // Intentionally process-lifetime: the proxies belong to Qt's Wayland
    // connection, which is torn down when QGuiApplication exits. Destroying
    // them from a static destructor could touch an already-disconnected
    // display.
    static KWinFakeInputState state;
    return state;
}

void onRegistryGlobal(void *data, wl_registry *registry, uint32_t name, const char *interface, uint32_t version)
{
    auto *state = static_cast<KWinFakeInputState *>(data);
    if (!state || state->fakeInput || std::strcmp(interface, org_kde_kwin_fake_input_interface.name) != 0) {
        return;
    }
    // KWaylandClient's FakeInput wrapper caps at v4 (no keyboard_keysym), so
    // bind the protocol directly at v6 on Qt's Wayland connection.
    if (version < ORG_KDE_KWIN_FAKE_INPUT_KEYBOARD_KEYSYM_SINCE_VERSION) {
        return;
    }

    state->fakeInput = static_cast<org_kde_kwin_fake_input *>(
        wl_registry_bind(registry, name, &org_kde_kwin_fake_input_interface,
                         ORG_KDE_KWIN_FAKE_INPUT_KEYBOARD_KEYSYM_SINCE_VERSION));
    if (!state->fakeInput) {
        return;
    }
    org_kde_kwin_fake_input_authenticate(state->fakeInput,
                                         "QuickBar",
                                         "Forward QuickBar generic menu shortcuts to the active application");
}

void onRegistryGlobalRemove(void *, wl_registry *, uint32_t)
{
}

const wl_registry_listener registryListener = {
    onRegistryGlobal,
    onRegistryGlobalRemove,
};

void initializeWaylandFakeInput()
{
    KWinFakeInputState &state = kwinFakeInputState();
    if (state.registry || !qGuiApp) {
        return;
    }

    auto *wayland = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>();
    if (!wayland) {
        return;
    }
    wl_display *display = wayland->display();
    if (!display) {
        return;
    }

    state.display = display;
    state.registry = wl_display_get_registry(display);
    if (!state.registry) {
        state.display = nullptr;
        return;
    }
    wl_registry_add_listener(state.registry, &registryListener, &state);
    // The Qt Wayland event loop dispatches the registry global events on the
    // default queue. Flushing here makes the bind request reach KWin promptly.
    wl_display_flush(display);
}

void sendKeysym(KWinFakeInputState &state, uint32_t keysym, uint32_t keyState)
{
    org_kde_kwin_fake_input_keyboard_keysym(state.fakeInput, keysym, keyState);
}

bool sendViaKWinFakeInput(const QKeyCombination &combination)
{
    KWinFakeInputState &state = kwinFakeInputState();
    if (!state.fakeInput) {
        return false;
    }

    const uint32_t keysym = keysymForQtKey(combination.key());
    if (!keysym) {
        return false;
    }

    struct ModifierKey {
        Qt::KeyboardModifier modifier;
        uint32_t keysym;
    };
    static constexpr ModifierKey modifierKeys[] = {
        {Qt::ControlModifier, keyControlL},
        {Qt::AltModifier, keyAltL},
        {Qt::MetaModifier, keySuperL},
        {Qt::ShiftModifier, keyShiftL},
    };

    const Qt::KeyboardModifiers modifiers = combination.keyboardModifiers();
    std::array<uint32_t, std::size(modifierKeys)> pressedModifiers{};
    std::size_t pressedModifierCount = 0;
    for (const ModifierKey &modifier : modifierKeys) {
        if (modifiers.testFlag(modifier.modifier)) {
            sendKeysym(state, modifier.keysym, WL_KEYBOARD_KEY_STATE_PRESSED);
            pressedModifiers[pressedModifierCount++] = modifier.keysym;
        }
    }

    sendKeysym(state, keysym, WL_KEYBOARD_KEY_STATE_PRESSED);
    sendKeysym(state, keysym, WL_KEYBOARD_KEY_STATE_RELEASED);

    while (pressedModifierCount > 0) {
        sendKeysym(state, pressedModifiers[--pressedModifierCount], WL_KEYBOARD_KEY_STATE_RELEASED);
    }

    // QMenu has already hidden its popup (and queued its teardown) before the
    // action's triggered() signal fires. Flushing now sends popup teardown and
    // the fake key events in order over the same connection, so KWin restores
    // keyboard focus to the application before processing the shortcut.
    wl_display_flush(state.display);
    return true;
}
#endif
} // namespace

MenuShortcutBridge::MenuShortcutBridge(QObject *parent)
    : QObject(parent)
{
#if QT_CONFIG(wayland)
    initializeWaylandFakeInput();
#endif
}

void MenuShortcutBridge::wireMenu(QMenu *menu)
{
    if (!menu) {
        return;
    }

    const auto actions = menu->findChildren<QAction *>();
    for (QAction *action : actions) {
        if (action->isSeparator() || action->shortcut().isEmpty()) {
            continue;
        }

        const QKeySequence shortcut = action->shortcut();
        connect(action, &QAction::triggered, this, [shortcut] {
            MenuShortcutSender::sendToActiveWindow(shortcut);
        });
    }
}

bool MenuShortcutSender::sendToActiveWindow(const QKeySequence &sequence)
{
    if (sequence.isEmpty()) {
        return false;
    }

    bool sent = false;
    for (int i = 0; i < sequence.count(); ++i) {
#if QT_CONFIG(wayland)
        sent = sendViaKWinFakeInput(sequence[i]) || sent;
#endif
    }
    return sent;
}

#include "moc_menushortcutsender.cpp"
