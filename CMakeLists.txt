cmake_minimum_required(VERSION 3.16)

project(quickbar VERSION 1.13 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Must be set before any Qt6 component that pulls in Qt6Qml (e.g. Quick)
set(QT_MAJOR_VERSION 6)
set(QT_DEFAULT_MAJOR_VERSION 6)

find_package(ECM REQUIRED NO_MODULE)
set(CMAKE_MODULE_PATH ${ECM_MODULE_PATH})

include(KDEInstallDirs)
include(KDECMakeSettings)
include(KDECompilerSettings NO_POLICY_SCOPE)
include(FeatureSummary)

# Core must be found first so Qt6CoreConfigExtras sets QT_DEFAULT_MAJOR_VERSION
find_package(Qt6 REQUIRED COMPONENTS Core)
find_package(Qt6 REQUIRED COMPONENTS Widgets WidgetsPrivate Quick DBus)
find_package(X11 QUIET)
find_package(Wayland REQUIRED COMPONENTS Client)
find_package(WaylandScanner REQUIRED)
find_package(PlasmaWaylandProtocols REQUIRED)
# Plasma::Plasma links KF6::ConfigCore, KF6::CoreAddons, etc. — find them before Plasma
# KStandardAction (desktop menu Redo) lives in KConfigWidgets.
find_package(KF6 REQUIRED COMPONENTS Config ConfigWidgets CoreAddons I18n Service WindowSystem)
# Desktop menu: Places model (KFilePlacesModel), URL opener (KIO::OpenUrlJob)
# and its error-dialog delegate. Distributions package KIO's component
# targets under the single umbrella config (KF6KIO).
find_package(KF6 REQUIRED COMPONENTS KIO JobWidgets)
# Desktop menu: current activity to pick the desktop containment on this screen.
find_package(PlasmaActivities REQUIRED)
find_package(Plasma 6.5 REQUIRED)
find_package(LibTaskManager REQUIRED)

# plasma_add_applet() needs libplasma 6.3+, and the
# org.kde.plasma.configuration QML module used by the config UI needs 6.5+.
# (Fedora 41's Plasma 6.2 / 6.4 fail with a cryptic
# "Unknown CMake command plasma_add_applet" or "No rule to make target
# .../org.kde.plasma.configuration" — fail early with a clear message.)
if(NOT COMMAND plasma_add_applet)
    message(FATAL_ERROR "plasma_add_applet() not provided by the found libplasma (${Plasma_VERSION}). QuickBar requires libplasma >= 6.5 (Plasma 6.5+).")
endif()

# libdbusmenuqt is vendored from plasma-workspace (not packaged separately on most distros)
add_subdirectory(third_party/libdbusmenuqt)

add_definitions(-DTRANSLATION_DOMAIN=\"plasma_applet_org.quickbar.globalmenu\")

plasma_add_applet(org.quickbar.globalmenu
    QML_SOURCES
        qml/main.qml
        qml/MenuDelegate.qml
        qml/AppNameLabel.qml
        qml/config.qml
        qml/configGeneral.qml
        qml/configCustomMenus.qml
        qml/configAbout.qml
    CPP_SOURCES
        src/quickbarapplet.cpp
        src/quickbarapplet.h
        src/appmenumodel.cpp
        src/appmenumodel.h
        src/app-patches/appmenupatch.h
        src/app-patches/apppatches.cpp
        src/app-patches/apppatches.h
        src/app-patches/firefox/firefoxmenupatch.cpp
        src/app-patches/firefox/firefoxmenupatch.h
        src/app-patches/unity/unitymenupatch.cpp
        src/app-patches/unity/unitymenupatch.h
        src/app-patches/unity/unitygmenuprovider.cpp
        src/app-patches/unity/unitygmenuprovider.h
        src/app-patches/zotero/zoteromenupatch.cpp
        src/app-patches/zotero/zoteromenupatch.h
        src/genericmenu.cpp
        src/genericmenu.h
        src/custommenu.cpp
        src/custommenu.h
        src/custommenustore.cpp
        src/custommenustore.h
        src/windowmenu.cpp
        src/windowmenu.h
        src/quickbaractions.h
        src/desktopmenu.cpp
        src/desktopmenu.h
        src/systemmenu.cpp
        src/systemmenu.h
        src/menushortcutsender.cpp
        src/menushortcutsender.h
        src/kwinscripts.cpp
        src/kwinscripts.h
        src/custommenucapture.cpp
        src/custommenucapture.h
    RESOURCES
        main.xml
    QML_ARGS
        DEPENDENCIES
            QtCore
            org.kde.plasma.core
            org.kde.kirigami
            org.kde.plasma.components
            org.kde.kcmutils
            org.kde.kquickcontrols
            org.kde.plasma.configuration
)

# KDECMakeSettings unsets CMAKE_LIBRARY_OUTPUT_DIRECTORY on Linux, which makes
# plasma_add_applet try to link into /plasma/applets (absolute path at FS root).
set_target_properties(org.quickbar.globalmenu PROPERTIES
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plasma/applets"
)

ecm_add_wayland_client_protocol(org.quickbar.globalmenu
    PROTOCOL "${PLASMA_WAYLAND_PROTOCOLS_DIR}/fake-input.xml"
    BASENAME fake-input
    PRIVATE_CODE
)

target_include_directories(org.quickbar.globalmenu PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_BINARY_DIR}
)

target_link_libraries(org.quickbar.globalmenu PRIVATE
    Qt::Core
    Qt::Widgets
    Qt::WidgetsPrivate
    Qt::Quick
    Qt::Qml
    Qt::DBus
    Plasma::Plasma
    Plasma::Activities
    KF6::I18n
    KF6::ConfigCore
    KF6::ConfigWidgets
    KF6::Service
    KF6::WindowSystem
    KF6::KIOFileWidgets
    KF6::KIOGui
    KF6::JobWidgets
    PW::LibTaskManager
    dbusmenuqt
    Wayland::Client
)

if(TARGET X11::X11)
    target_link_libraries(org.quickbar.globalmenu PRIVATE X11::X11)
endif()

# compile i18n strings into project
ki18n_install(po)

feature_summary(WHAT ALL FATAL_ON_MISSING_REQUIRED_PACKAGES)
