/*
    SPDX-FileCopyrightText: 2026 QuickBar contributors

    SPDX-License-Identifier: GPL-2.0-or-later
*/

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Dialogs as QtDialogs
import QtQuick.Layouts

import org.kde.kcmutils as KCMUtils
import org.kde.kirigami as Kirigami
import org.kde.kquickcontrols 2.0
import plasma.applet.org.quickbar.globalmenu

KCMUtils.SimpleKCM {
    id: page

    title: i18nc("@title:window", "Custom Menus")

    property string cfg_customMenus: "[]"
    readonly property string cfg_customMenusDefault: "[]"

    onCfg_customMenusChanged: {
        if (String(cfg_customMenus) !== backend.lastSerialized) {
            backend.loadFromConfig(cfg_customMenus)
            backend.syncStore()
        }
    }

    Component.onCompleted: backend.loadInitial(cfg_customMenus)

    CustomMenuStore {
        id: menuStore
    }

    QtObject {
        id: backend

        property string lastSerialized: "[]"
        property var apps: []
        property int currentAppIndex: -1
        property int appsRevision: 0
        property int treeRevision: 0
        property string selectedKey: ""
        property string captureError: ""
        property string fileMessage: ""
        property bool fileMessageIsError: false

        readonly property var currentApp: {
            appsRevision
            currentAppIndex
            return apps[currentAppIndex] || null
        }

        readonly property string currentAppName: {
            appsRevision
            currentAppIndex
            const app = apps[currentAppIndex]
            return app ? app.name : ""
        }

        readonly property string currentPattern: {
            appsRevision
            currentAppIndex
            const app = apps[currentAppIndex]
            return app ? app.pattern : ""
        }

        readonly property var appChoices: {
            appsRevision
            return apps.map(function(app) { return app.name })
        }

        readonly property var flatRows: {
            treeRevision
            currentAppIndex
            const app = apps[currentAppIndex]
            if (!app) {
                return []
            }
            const out = []
            const walk = function(list, parentPath, depth) {
                for (let i = 0; i < list.length; ++i) {
                    const node = list[i]
                    const path = parentPath.concat([i])
                    const key = path.join(".")
                    out.push({
                        key: key,
                        depth: depth,
                        kind: node.kind,
                        label: node.label || "",
                        shortcut: node.shortcut || "",
                        collapsed: !!node.collapsed,
                        hasChildren: node.kind === "menu" && !!node.children && node.children.length > 0
                    })
                    if (node.kind === "menu" && !!node.children && !node.collapsed) {
                        walk(node.children, path, depth + 1)
                    }
                }
            }
            walk(app.tree, [], 0)
            return out
        }

        function normalizeShortcutText(text) {
            const raw = String(text || "")
            if (raw === "") {
                return ""
            }
            const normalized = menuStore.normalizeShortcut(raw)
            return normalized !== "" ? normalized : raw
        }

        function serializeNode(node) {
            if (!node) {
                return null
            }
            if (node.kind === "separator") {
                return { kind: "separator" }
            }
            if (node.kind === "menu") {
                return {
                    kind: "menu",
                    label: node.label || "",
                    children: serializeTree(node.children || [])
                }
            }
            return {
                kind: "action",
                label: node.label || "",
                shortcut: normalizeShortcutText(node.shortcut || "")
            }
        }

        function serializeTree(list) {
            const out = []
            if (!Array.isArray(list)) {
                return out
            }
            for (let i = 0; i < list.length; ++i) {
                const node = serializeNode(list[i])
                if (node) {
                    out.push(node)
                }
            }
            return out
        }

        function serializeApp(app) {
            if (!app) {
                return null
            }
            return {
                name: app.name || "",
                pattern: app.pattern || "",
                tree: serializeTree(app.tree || [])
            }
        }

        function serializeApps() {
            const out = []
            for (let i = 0; i < apps.length; ++i) {
                const app = serializeApp(apps[i])
                if (app) {
                    out.push(app)
                }
            }
            return out
        }

        function commit() {
            const json = JSON.stringify(serializeApps())
            lastSerialized = json
            fileMessage = ""
            fileMessageIsError = false
            menuStore.saveStored(json)
            if (String(page.cfg_customMenus) === json) {
                return
            }
            page.cfg_customMenus = json
        }

        function syncStore() {
            menuStore.saveStored(lastSerialized)
        }

        function loadInitial(raw) {
            const stored = menuStore.loadStored()
            const rawText = raw ? String(raw) : ""
            const hasStored = stored.trim() !== ""
            const hasConfig = rawText.trim() !== "" && rawText.trim() !== "[]"
            loadFromConfig((hasConfig || !hasStored) ? rawText : stored)
            const normalized = lastSerialized
            // Migrate configuration to the external store, and keep a newly
            // added widget's configuration in sync with the restored store.
            menuStore.saveStored(normalized)
            if (String(page.cfg_customMenus) !== normalized) {
                page.cfg_customMenus = normalized
            }
        }

        function setFileMessage(message, isError) {
            fileMessage = message || ""
            fileMessageIsError = !!isError
        }

        function exportAppJson() {
            const app = serializeApp(currentApp)
            if (!app) {
                return ""
            }
            return JSON.stringify([app], null, 2) + "\n"
        }

        function suggestedExportUrl() {
            return menuStore.suggestedExportUrl(currentAppName)
        }

        function exportAppToFile(url) {
            if (!currentApp) {
                return false
            }
            const appName = currentAppName || i18n("Application")
            if (!menuStore.writeFile(url, exportAppJson())) {
                setFileMessage(i18n("Could not write the export file."), true)
                return false
            }
            setFileMessage(i18n("Exported “%1”.", appName), false)
            return true
        }

        function importAppsFromText(text) {
            let parsed = null
            try {
                parsed = JSON.parse(String(text || ""))
            } catch (e) {
                setFileMessage(i18n("The selected file is not valid JSON."), true)
                return false
            }

            let list = []
            if (Array.isArray(parsed)) {
                list = parsed
            } else if (parsed && typeof parsed === "object" && Array.isArray(parsed.tree)) {
                list = [parsed]
            }

            const candidates = []
            for (let i = 0; i < list.length; ++i) {
                const raw = list[i]
                if (!raw || typeof raw !== "object" || !Array.isArray(raw.tree)) {
                    continue
                }
                const app = normalizeApp(raw)
                if (app) {
                    candidates.push(app)
                }
            }
            if (candidates.length === 0) {
                setFileMessage(i18n("The selected file does not contain a valid custom menu."), true)
                return false
            }

            let added = 0
            let updated = 0
            let firstIndex = -1
            for (let i = 0; i < candidates.length; ++i) {
                const imported = candidates[i]
                let existingIndex = -1
                for (let j = 0; j < apps.length; ++j) {
                    if (apps[j].name === imported.name) {
                        existingIndex = j
                        break
                    }
                }
                if (existingIndex >= 0) {
                    apps[existingIndex] = imported
                    updated++
                    if (firstIndex < 0) {
                        firstIndex = existingIndex
                    }
                } else {
                    apps.push(imported)
                    added++
                    if (firstIndex < 0) {
                        firstIndex = apps.length - 1
                    }
                }
            }

            currentAppIndex = firstIndex
            selectedKey = ""
            captureError = ""
            appsRevision++
            treeRevision++
            commit()

            const parts = []
            if (updated > 0) {
                parts.push(i18np("%1 application updated", "%1 applications updated", updated))
            }
            if (added > 0) {
                parts.push(i18np("%1 application added", "%1 applications added", added))
            }
            setFileMessage(i18n("Import complete: %1.", parts.join(", ")), false)
            return true
        }

        function importAppsFromFile(url) {
            const text = menuStore.readFile(url)
            if (text === "") {
                setFileMessage(i18n("Could not read the selected file."), true)
                return false
            }
            return importAppsFromText(text)
        }

        function normalizeNode(raw) {
            if (!raw || typeof raw !== "object") {
                return null
            }
            if (raw.kind === "separator") {
                return { kind: "separator" }
            }
            if (raw.kind === "menu") {
                const children = []
                if (Array.isArray(raw.children)) {
                    for (let i = 0; i < raw.children.length; ++i) {
                        const child = normalizeNode(raw.children[i])
                        if (child) {
                            children.push(child)
                        }
                    }
                }
                return {
                    kind: "menu",
                    label: String(raw.label || ""),
                    children: children,
                    collapsed: false
                }
            }
            if (raw.kind === "action") {
                return {
                    kind: "action",
                    label: String(raw.label || ""),
                    shortcut: normalizeShortcutText(raw.shortcut || "")
                }
            }
            return null
        }

        function normalizeApp(raw) {
            if (!raw || typeof raw !== "object") {
                return null
            }
            const tree = []
            if (Array.isArray(raw.tree)) {
                for (let i = 0; i < raw.tree.length; ++i) {
                    const node = normalizeNode(raw.tree[i])
                    // Separators cannot live in the top-level menu bar.
                    if (node && node.kind !== "separator") {
                        tree.push(node)
                    }
                }
            }
            return {
                name: String(raw.name || ""),
                pattern: String(raw.pattern || ""),
                tree: tree
            }
        }

        function loadFromConfig(raw) {
            let parsed = []
            const text = raw ? String(raw) : ""
            if (text.trim() !== "") {
                try {
                    parsed = JSON.parse(text)
                } catch (e) {
                    console.warn("QuickBar: cannot parse custom menus configuration:", e)
                    parsed = []
                }
            }
            if (!Array.isArray(parsed)) {
                parsed = []
            }
            const normalized = []
            for (let i = 0; i < parsed.length; ++i) {
                const app = normalizeApp(parsed[i])
                if (app) {
                    normalized.push(app)
                }
            }
            apps = normalized
            if (apps.length === 0) {
                currentAppIndex = -1
            } else if (currentAppIndex < 0 || currentAppIndex >= apps.length) {
                currentAppIndex = 0
            }
            selectedKey = ""
            captureError = ""
            fileMessage = ""
            fileMessageIsError = false
            lastSerialized = JSON.stringify(serializeApps())
            appsRevision++
            treeRevision++
        }

        function makeNode(kind) {
            if (kind === "menu") {
                return {
                    kind: "menu",
                    label: i18nc("@item default menu label", "New Menu"),
                    children: [],
                    collapsed: false
                }
            }
            if (kind === "separator") {
                return { kind: "separator" }
            }
            return {
                kind: "action",
                label: i18nc("@item default action label", "New Action"),
                shortcut: ""
            }
        }

        // Matching: regex always; invalid regex falls back to literal substring match.
        function matchesPattern(pattern, applicationName) {
            if (!pattern || !applicationName) {
                return false
            }
            try {
                return new RegExp(pattern, "i").test(applicationName)
            } catch (e) {
                return applicationName.toLowerCase().indexOf(String(pattern).toLowerCase()) !== -1
            }
        }

        function pathFromKey(key) {
            if (!key) {
                return []
            }
            return String(key).split(".").map(Number)
        }

        function getNodeByPath(path) {
            const app = currentApp
            if (!app || path.length === 0) {
                return null
            }
            let node = null
            let list = app.tree
            for (let i = 0; i < path.length; ++i) {
                node = list[path[i]]
                if (!node) {
                    return null
                }
                if (i < path.length - 1) {
                    if (node.kind !== "menu") {
                        return null
                    }
                    if (!node.children) {
                        node.children = []
                    }
                    list = node.children
                }
            }
            return node
        }

        function getParentListByPath(path) {
            const app = currentApp
            if (!app || path.length === 0) {
                return null
            }
            let list = app.tree
            for (let i = 0; i < path.length - 1; ++i) {
                const node = list[path[i]]
                if (!node || node.kind !== "menu") {
                    return null
                }
                if (!node.children) {
                    node.children = []
                }
                list = node.children
            }
            return list
        }

        function updateFlatRow(key, field, value) {
            const rows = flatRows
            for (let i = 0; i < rows.length; ++i) {
                if (rows[i].key === key) {
                    rows[i][field] = value
                    return
                }
            }
        }

        function insertNodeFor(key, kind) {
            const app = currentApp
            if (!app) {
                return
            }
            const node = key === "" ? null : getNodeByPath(pathFromKey(key))
            if (kind === "separator") {
                // Separators cannot be added at the top level of the menu bar.
                if (!node) {
                    return
                }
                if (node.kind !== "menu") {
                    const parentList = getParentListByPath(pathFromKey(key))
                    if (!parentList || parentList === app.tree) {
                        return
                    }
                }
            }
            let newKey = ""
            if (!node) {
                const idx = app.tree.length
                app.tree.push(makeNode(kind))
                newKey = String(idx)
            } else if (node.kind === "menu") {
                if (!node.children) {
                    node.children = []
                }
                node.collapsed = false
                const idx = node.children.length
                node.children.push(makeNode(kind))
                newKey = key + "." + idx
            } else {
                const path = pathFromKey(key)
                const list = getParentListByPath(path)
                if (!list) {
                    return
                }
                const idx = path[path.length - 1]
                list.splice(idx + 1, 0, makeNode(kind))
                const parentPath = path.slice(0, -1)
                newKey = parentPath.concat([idx + 1]).join(".")
            }
            selectedKey = newKey
            treeRevision++
            commit()
        }

        function setNodeLabel(key, text) {
            const node = getNodeByPath(pathFromKey(key))
            if (!node || node.kind === "separator" || node.label === text) {
                return
            }
            node.label = text
            updateFlatRow(key, "label", text)
            commit()
        }

        function setNodeShortcut(key, text) {
            const node = getNodeByPath(pathFromKey(key))
            if (!node || node.kind !== "action" || node.shortcut === text) {
                return
            }
            node.shortcut = text
            updateFlatRow(key, "shortcut", text)
            commit()
        }

        function toggleCollapsed(key) {
            const node = getNodeByPath(pathFromKey(key))
            if (!node || node.kind !== "menu") {
                return
            }
            node.collapsed = !node.collapsed
            treeRevision++
        }

        function findKeyOfNode(target) {
            const app = currentApp
            if (!app || !target) {
                return ""
            }
            const search = function(list, prefix) {
                for (let i = 0; i < list.length; ++i) {
                    const node = list[i]
                    const path = prefix.concat([i])
                    if (node === target) {
                        return path.join(".")
                    }
                    if (node.kind === "menu" && !!node.children) {
                        const found = search(node.children, path)
                        if (found !== "") {
                            return found
                        }
                    }
                }
                return ""
            }
            return search(app.tree, [])
        }

        function canDrop(sourceKey, targetKey, mode) {
            const app = currentApp
            if (!app || !sourceKey || !targetKey || sourceKey === targetKey) {
                return false
            }
            if (String(targetKey).indexOf(sourceKey + ".") === 0) {
                return false
            }
            if (mode !== "before" && mode !== "after" && mode !== "inside") {
                return false
            }
            const srcPath = pathFromKey(sourceKey)
            const dstPath = pathFromKey(targetKey)
            if (srcPath.length === 0 || dstPath.length === 0) {
                return false
            }
            const sourceNode = getNodeByPath(srcPath)
            const targetNode = getNodeByPath(dstPath)
            const targetList = getParentListByPath(dstPath)
            if (!sourceNode || !targetNode || !targetList) {
                return false
            }
            if (mode === "inside" && targetNode.kind !== "menu") {
                return false
            }
            // Menu bar separators are not allowed: separators may only live inside
            // a menu, never in the top-level menu bar list.
            if (sourceNode.kind === "separator" && mode !== "inside" && targetList === app.tree) {
                return false
            }
            return true
        }

        // Move sourceKey relative to targetKey. mode is "before"/"after" (sibling
        // of target, at target's nesting depth) or "inside" (append as a child of
        // a menu target). Dropping into itself or a descendant is rejected.
        function dropNode(sourceKey, targetKey, mode) {
            const app = currentApp
            if (!app || !canDrop(sourceKey, targetKey, mode)) {
                return false
            }
            const srcPath = pathFromKey(sourceKey)
            const dstPath = pathFromKey(targetKey)
            const sourceNode = getNodeByPath(srcPath)
            const sourceList = getParentListByPath(srcPath)
            const targetNode = getNodeByPath(dstPath)
            const targetList = getParentListByPath(dstPath)
            if (!sourceNode || !sourceList || !targetNode || !targetList) {
                return false
            }
            const sourceIndex = sourceList.indexOf(sourceNode)
            if (sourceIndex < 0) {
                return false
            }
            if (mode === "inside") {
                sourceList.splice(sourceIndex, 1)
                if (!targetNode.children) {
                    targetNode.children = []
                }
                targetNode.children.push(sourceNode)
                targetNode.collapsed = false
            } else {
                sourceList.splice(sourceIndex, 1)
                const targetIndex = targetList.indexOf(targetNode)
                if (targetIndex < 0) {
                    return false
                }
                const insertIndex = mode === "before" ? targetIndex : targetIndex + 1
                targetList.splice(insertIndex, 0, sourceNode)
            }
            const newKey = findKeyOfNode(sourceNode)
            if (newKey !== "") {
                selectedKey = newKey
            }
            treeRevision++
            commit()
            return true
        }

        function deleteNode(key) {
            const path = pathFromKey(key)
            if (path.length === 0) {
                return
            }
            const list = getParentListByPath(path)
            const idx = path[path.length - 1]
            if (!list || idx < 0 || idx >= list.length) {
                return
            }
            list.splice(idx, 1)
            if (selectedKey === key || String(selectedKey).indexOf(key + ".") === 0) {
                selectedKey = ""
            }
            treeRevision++
            commit()
        }

        function selectApp(index) {
            if (index < 0 || index >= apps.length) {
                return
            }
            currentAppIndex = index
            selectedKey = ""
            captureError = ""
            fileMessage = ""
            fileMessageIsError = false
        }

        function defaultActionNode(label, shortcut) {
            return {
                kind: "action",
                label: label,
                shortcut: shortcut
            }
        }

        function addApp() {
            const newApp = {
                name: i18nc("@item default application name", "New Application"),
                pattern: "",
                tree: [
                    {
                        kind: "menu",
                        label: i18nc("@menu default menu label", "&File"),
                        collapsed: false,
                        children: [
                            defaultActionNode(i18nc("@item default action label", "&New"), "Ctrl+N"),
                            defaultActionNode(i18nc("@item default action label", "&Open"), "Ctrl+O"),
                            defaultActionNode(i18nc("@item default action label", "&Save"), "Ctrl+S"),
                            defaultActionNode(i18nc("@item default action label", "Save &As"), "Ctrl+Shift+S"),
                            defaultActionNode(i18nc("@item default action label", "&Close"), "Ctrl+W"),
                            defaultActionNode(i18nc("@item default action label", "&Quit"), "Ctrl+Q")
                        ]
                    },
                    {
                        kind: "menu",
                        label: i18nc("@menu default menu label", "&Edit"),
                        collapsed: false,
                        children: [
                            defaultActionNode(i18nc("@item default action label", "&Undo"), "Ctrl+Z"),
                            defaultActionNode(i18nc("@item default action label", "&Redo"), "Ctrl+Shift+Z"),
                            defaultActionNode(i18nc("@item default action label", "Cu&t"), "Ctrl+X"),
                            defaultActionNode(i18nc("@item default action label", "&Copy"), "Ctrl+C"),
                            defaultActionNode(i18nc("@item default action label", "&Paste"), "Ctrl+V"),
                            defaultActionNode(i18nc("@item default action label", "Select &All"), "Ctrl+A")
                        ]
                    },
                    {
                        kind: "menu",
                        label: i18nc("@menu default menu label", "&Help"),
                        collapsed: false,
                        children: []
                    }
                ]
            }
            apps.push(newApp)
            appsRevision++
            currentAppIndex = apps.length - 1
            selectedKey = "0.0"
            captureError = ""
            treeRevision++
            commit()
        }

        function duplicateApp() {
            const app = currentApp
            if (!app) {
                return
            }
            const clone = {
                name: i18nc("@item copied application name", "%1 Copy", app.name),
                pattern: app.pattern,
                tree: serializeTree(app.tree)
            }
            apps.push(clone)
            appsRevision++
            currentAppIndex = apps.length - 1
            selectedKey = ""
            captureError = ""
            treeRevision++
            commit()
        }

        function deleteApp() {
            if (apps.length === 0) {
                return
            }
            apps.splice(currentAppIndex, 1)
            if (apps.length === 0) {
                currentAppIndex = -1
            } else if (currentAppIndex >= apps.length) {
                currentAppIndex = apps.length - 1
            }
            selectedKey = ""
            captureError = ""
            appsRevision++
            treeRevision++
            commit()
        }

        function setCurrentName(text) {
            const app = currentApp
            if (!app || app.name === text) {
                return
            }
            app.name = text
            appsRevision++
            commit()
        }

        function setCurrentPattern(text) {
            const app = currentApp
            if (!app || app.pattern === text) {
                return
            }
            app.pattern = text
            appsRevision++
            commit()
        }

        function applyCapture(name, applicationName) {
            const app = currentApp
            if (!app) {
                return
            }
            if (name) {
                app.name = name
            }
            if (applicationName) {
                app.pattern = applicationName
            }
            captureError = ""
            appsRevision++
            commit()
        }
    }

    CustomMenuCapture {
        id: windowCapture

        onCaptured: function(name, applicationName) {
            backend.applyCapture(name, applicationName)
        }

        onCanceled: backend.captureError = ""

        onFailed: function(message) {
            backend.captureError = message
        }
    }

    QtDialogs.FileDialog {
        id: exportDialog
        title: i18n("Export Custom Menu")
        fileMode: QtDialogs.FileDialog.SaveFile
        defaultSuffix: "json"
        nameFilters: [i18n("Custom menu files (*.json)"), i18n("All files (*)")]
        onAccepted: backend.exportAppToFile(exportDialog.selectedFile)
    }

    QtDialogs.FileDialog {
        id: importDialog
        title: i18n("Import Custom Menu")
        fileMode: QtDialogs.FileDialog.OpenFile
        nameFilters: [i18n("Custom menu files (*.json)"), i18n("All files (*)")]
        onAccepted: backend.importAppsFromFile(importDialog.selectedFile)
    }

    ColumnLayout {
        id: pageContent

        spacing: Kirigami.Units.largeSpacing

        QQC2.Label {
            Layout.fillWidth: true
            text: i18n("Define custom menu bars for applications that do not provide a global menu. A matching custom menu takes precedence over the application's own menu. Custom menus are saved automatically and restored even if the widget is removed.")
            wrapMode: Text.WordWrap
            color: Kirigami.Theme.disabledTextColor
        }

        // Application selection and matching rules.
        Rectangle {
            id: appEditor

            // Shrink the fixed label column slightly in narrow dialogs so the
            // application actions and fields keep fitting without overflowing.
            readonly property int labelWidth: Math.max(120, Math.min(130, Math.round(width * 0.22)))

            Layout.fillWidth: true
            implicitHeight: appContent.implicitHeight + 32
            color: Kirigami.Theme.alternateBackgroundColor
            radius: 6
            border.width: 1
            border.color: Qt.rgba(Kirigami.Theme.textColor.r, Kirigami.Theme.textColor.g, Kirigami.Theme.textColor.b, 0.14)

            ColumnLayout {
                id: appContent
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.margins: 16
                spacing: 12

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8

                    QQC2.Label {
                        text: i18n("Application:")
                        Layout.preferredWidth: appEditor.labelWidth
                        horizontalAlignment: Text.AlignRight
                    }

                    QQC2.ComboBox {
                        id: appCombo
                        Layout.fillWidth: true
                        Layout.minimumWidth: 70
                        Layout.preferredWidth: 180
                        Layout.maximumWidth: 260
                        model: backend.appChoices
                        currentIndex: backend.currentAppIndex
                        enabled: backend.apps.length > 0
                        onActivated: function(index) {
                            backend.selectApp(index)
                        }
                    }

                    QQC2.Button {
                        text: i18n("Add")
                        icon.name: "list-add"
                        onClicked: backend.addApp()
                    }

                    QQC2.Button {
                        text: i18n("Duplicate")
                        icon.name: "window-duplicate"
                        enabled: backend.apps.length > 0
                        onClicked: backend.duplicateApp()
                    }

                    QQC2.Button {
                        text: i18n("Delete")
                        icon.name: "edit-delete"
                        enabled: backend.apps.length > 0
                        onClicked: backend.deleteApp()
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8

                    Item {
                        Layout.preferredWidth: appEditor.labelWidth
                        Layout.preferredHeight: 1
                    }

                    QQC2.Button {
                        text: i18n("Export…")
                        icon.name: "document-export"
                        enabled: !!backend.currentApp
                        onClicked: {
                            exportDialog.selectedFile = backend.suggestedExportUrl()
                            exportDialog.open()
                        }

                        QQC2.ToolTip.visible: hovered
                        QQC2.ToolTip.text: i18n("Export the selected application's custom menu to a JSON file")
                    }

                    QQC2.Button {
                        text: i18n("Import…")
                        icon.name: "document-import"
                        onClicked: importDialog.open()

                        QQC2.ToolTip.visible: hovered
                        QQC2.ToolTip.text: i18n("Import custom menus from a JSON file, merging by application name")
                    }

                    Item {
                        Layout.fillWidth: true
                    }
                }

                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 1
                    color: Qt.rgba(Kirigami.Theme.textColor.r, Kirigami.Theme.textColor.g, Kirigami.Theme.textColor.b, 0.10)
                }

                QQC2.Label {
                    Layout.fillWidth: true
                    visible: backend.apps.length === 0
                    text: i18n("No custom menus yet. Click Add to create one.")
                    wrapMode: Text.WordWrap
                    color: Kirigami.Theme.disabledTextColor
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 12

                    QQC2.Label {
                        text: i18n("Application name:")
                        Layout.preferredWidth: appEditor.labelWidth
                        horizontalAlignment: Text.AlignRight
                    }

                    QQC2.TextField {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 120
                        Layout.preferredWidth: 360
                        Layout.maximumWidth: 440
                        enabled: !!backend.currentApp
                        text: backend.currentAppName
                        placeholderText: i18n("Application name")
                        selectByMouse: true
                        onEditingFinished: backend.setCurrentName(text)
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 12

                    QQC2.Label {
                        text: i18n("Application name pattern:")
                        Layout.preferredWidth: appEditor.labelWidth
                        horizontalAlignment: Text.AlignRight
                        wrapMode: Text.WordWrap
                    }

                    QQC2.TextField {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 120
                        Layout.preferredWidth: 360
                        Layout.maximumWidth: 440
                        enabled: !!backend.currentApp
                        text: backend.currentPattern
                        placeholderText: i18n("firefox|librewolf")
                        selectByMouse: true
                        onEditingFinished: backend.setCurrentPattern(text)
                    }

                    QQC2.Button {
                        id: captureButton
                        text: windowCapture.busy ? i18n("Select a window…") : i18n("Pick window…")
                        icon.name: "window"
                        enabled: !!backend.currentApp && !windowCapture.busy
                        onClicked: {
                            backend.captureError = ""
                            windowCapture.pickWindow()
                        }

                        QQC2.ToolTip.visible: hovered
                        QQC2.ToolTip.text: i18n("Click a window to capture its application name")
                    }
                }

                QQC2.Label {
                    Layout.fillWidth: true
                    visible: windowCapture.busy
                    text: i18n("Click an application window to capture its application name. Press Esc to cancel.")
                    wrapMode: Text.WordWrap
                    color: Kirigami.Theme.highlightColor
                }

                QQC2.Label {
                    Layout.fillWidth: true
                    visible: backend.captureError !== "" && !windowCapture.busy
                    text: backend.captureError
                    wrapMode: Text.WordWrap
                    color: Kirigami.Theme.negativeTextColor
                }

                QQC2.Label {
                    Layout.fillWidth: true
                    visible: backend.fileMessage !== ""
                    text: backend.fileMessage
                    wrapMode: Text.WordWrap
                    color: backend.fileMessageIsError ? Kirigami.Theme.negativeTextColor : Kirigami.Theme.highlightColor
                }
            }
        }

        // Menu tree editor.
        Rectangle {
            id: treePanel

            readonly property real shortcutColumnWidth: Math.max(150, Math.min(210, Math.round(width * 0.28)))
            readonly property real addColumnWidth: 58
            readonly property real deleteColumnWidth: 30
            readonly property real rowIndent: width < 600 ? 14 : 22
            readonly property int maxVisibleDepth: width < 600 ? 6 : 12
            function rowLeftMargin(depth) {
                return 8 + Math.min(depth, maxVisibleDepth) * rowIndent
            }

            // Drag-and-drop state.
            readonly property bool dragging: dragSourceKey !== ""
            property string dragSourceKey: ""
            property string dragOverKey: ""
            property string dragDropMode: "" // "before" | "after" | "inside"
            property string dragLabel: ""
            property point dragPointer: Qt.point(0, 0) // in treePanel coordinates
            property int dragScrollDirection: 0

            Layout.fillWidth: true
            Layout.preferredHeight: 480
            color: Kirigami.Theme.alternateBackgroundColor
            radius: 6
            border.width: 1
            border.color: Qt.rgba(Kirigami.Theme.textColor.r, Kirigami.Theme.textColor.g, Kirigami.Theme.textColor.b, 0.14)
            enabled: !!backend.currentApp

            function rowAtViewport(x, y) {
                if (x < 0 || y < 0 || x > treeList.width || y > treeList.height) {
                    return null
                }
                for (let i = 0; i < treeList.count; ++i) {
                    const item = treeList.itemAtIndex(i)
                    if (!item) {
                        continue
                    }
                    const topLeft = item.mapToItem(treeList, 0, 0)
                    if (y >= topLeft.y && y < topLeft.y + item.height) {
                        return {
                            index: i,
                            key: item.nodeKey,
                            kind: item.nodeKind,
                            top: topLeft.y,
                            height: item.height
                        }
                    }
                }
                return null
            }

            function updateDragScroll(listPos) {
                if (listPos.y < 30) {
                    dragScrollDirection = -1
                } else if (listPos.y > treeList.height - 30) {
                    dragScrollDirection = 1
                } else {
                    dragScrollDirection = 0
                }
            }

            function refreshDropTarget() {
                if (!dragging) {
                    return
                }
                const listPos = treeList.mapFromItem(treePanel, dragPointer.x, dragPointer.y)
                const inside = listPos.x >= 0 && listPos.y >= 0
                    && listPos.x <= treeList.width && listPos.y <= treeList.height
                if (!inside) {
                    dragOverKey = ""
                    dragDropMode = ""
                    dragScrollDirection = 0
                    return
                }
                updateDragScroll(listPos)
                const target = rowAtViewport(listPos.x, listPos.y)
                if (!target) {
                    dragOverKey = ""
                    dragDropMode = ""
                    return
                }
                const localY = listPos.y - target.top
                let mode = "after"
                if (target.kind === "menu" && localY > target.height * 0.25 && localY < target.height * 0.75) {
                    mode = "inside"
                } else if (localY < target.height * 0.5) {
                    mode = "before"
                }
                if (!backend.canDrop(dragSourceKey, target.key, mode)) {
                    dragOverKey = ""
                    dragDropMode = ""
                    return
                }
                dragOverKey = target.key
                dragDropMode = mode
            }

            function updateDragPosition(posInPanel) {
                dragPointer = Qt.point(posInPanel.x, posInPanel.y)
                refreshDropTarget()
            }

            function finishDrag() {
                const sourceKey = dragSourceKey
                const targetKey = dragOverKey
                const mode = dragDropMode
                resetDrag()
                if (sourceKey !== "" && targetKey !== "" && mode !== "") {
                    const b = backend
                    Qt.callLater(function() {
                        b.dropNode(sourceKey, targetKey, mode)
                    })
                }
            }

            function resetDrag() {
                dragSourceKey = ""
                dragOverKey = ""
                dragDropMode = ""
                dragLabel = ""
                dragScrollDirection = 0
            }

            Timer {
                interval: 40
                repeat: true
                running: treePanel.dragging && treePanel.dragScrollDirection !== 0
                onTriggered: {
                    const maxY = Math.max(0, treeList.contentHeight - treeList.height)
                    const nextY = Math.max(0, Math.min(maxY, treeList.contentY + treePanel.dragScrollDirection * 10))
                    if (nextY !== treeList.contentY) {
                        treeList.contentY = nextY
                        treePanel.refreshDropTarget()
                    }
                }
            }

            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 16
                spacing: 8

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8

                    QQC2.Label {
                        text: i18n("Menu structure")
                        font.bold: true
                    }

                    Item {
                        Layout.fillWidth: true
                    }

                    QQC2.Label {
                        text: i18n("Drag rows to reorder or nest entries")
                        color: Kirigami.Theme.disabledTextColor
                        font: Kirigami.Theme.smallFont
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    Layout.leftMargin: 9
                    spacing: 4

                    Item {
                        Layout.preferredWidth: 20
                        Layout.preferredHeight: 1
                    }
                    Item {
                        Layout.preferredWidth: 20
                        Layout.preferredHeight: 1
                    }
                    Item {
                        Layout.preferredWidth: 16
                        Layout.preferredHeight: 1
                    }

                    QQC2.Label {
                        Layout.fillWidth: true
                        text: i18n("Label")
                        color: Kirigami.Theme.disabledTextColor
                        font: Kirigami.Theme.smallFont
                    }

                    QQC2.Label {
                        Layout.preferredWidth: treePanel.shortcutColumnWidth
                        text: i18n("Shortcut")
                        color: Kirigami.Theme.disabledTextColor
                        font: Kirigami.Theme.smallFont
                    }

                    QQC2.Label {
                        Layout.preferredWidth: treePanel.addColumnWidth
                        text: i18n("Add")
                        color: Kirigami.Theme.disabledTextColor
                        font: Kirigami.Theme.smallFont
                    }

                    Item {
                        Layout.preferredWidth: treePanel.deleteColumnWidth
                        Layout.preferredHeight: 1
                    }
                }

                Rectangle {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    color: Kirigami.Theme.backgroundColor
                    radius: 4
                    border.width: 1
                    border.color: Qt.rgba(Kirigami.Theme.textColor.r, Kirigami.Theme.textColor.g, Kirigami.Theme.textColor.b, 0.10)
                    clip: true

                    ListView {
                        id: treeList
                        anchors.fill: parent
                        clip: true
                        boundsBehavior: Flickable.StopAtBounds
                        interactive: !treePanel.dragging
                        model: backend.flatRows
                        spacing: 0

                        QQC2.ScrollBar.vertical: QQC2.ScrollBar {
                            policy: QQC2.ScrollBar.AsNeeded
                        }

                        delegate: Rectangle {
                            id: row

                            required property var modelData
                            required property int index

                            objectName: "row_" + modelData.key

                            readonly property string nodeKey: modelData.key
                            readonly property string nodeKind: modelData.kind
                            readonly property bool isSelected: backend.selectedKey === nodeKey
                            readonly property bool isDragged: treePanel.dragging && treePanel.dragSourceKey === nodeKey

                            width: treeList.width
                            height: modelData.kind === "separator" ? 36 : 46
                            opacity: isDragged ? 0.45 : 1.0
                            color: isSelected
                                ? Qt.rgba(Kirigami.Theme.highlightColor.r, Kirigami.Theme.highlightColor.g, Kirigami.Theme.highlightColor.b, 0.20)
                                : (rowHover.hovered
                                    ? Qt.rgba(Kirigami.Theme.textColor.r, Kirigami.Theme.textColor.g, Kirigami.Theme.textColor.b, 0.05)
                                    : "transparent")

                            HoverHandler {
                                id: rowHover
                            }

                            MouseArea {
                                anchors.fill: parent
                                onClicked: backend.selectedKey = row.nodeKey
                            }

                            Rectangle {
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.bottom: parent.bottom
                                height: 1
                                color: Qt.rgba(Kirigami.Theme.textColor.r, Kirigami.Theme.textColor.g, Kirigami.Theme.textColor.b, 0.06)
                            }

                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: treePanel.rowLeftMargin(row.modelData.depth)
                                anchors.rightMargin: 8
                                spacing: 4

                                // Drag handle: reorder / nest by dragging a row.
                                Item {
                                    Layout.preferredWidth: 20
                                    Layout.preferredHeight: 26

                                    Kirigami.Icon {
                                        anchors.centerIn: parent
                                        width: 16
                                        height: 16
                                        source: "handle-sort-symbolic"
                                        opacity: dragHandleArea.containsMouse || row.isSelected || dragHandleArea.dragStarted ? 1.0 : 0.55
                                    }

                                    MouseArea {
                                        id: dragHandleArea
                                        anchors.fill: parent
                                        objectName: "dragHandleArea_" + row.nodeKey
                                        hoverEnabled: true
                                        preventStealing: true
                                        cursorShape: dragStarted ? Qt.ClosedHandCursor : Qt.OpenHandCursor

                                        property bool dragStarted: false
                                        property point pressRootPos: Qt.point(0, 0)
                                        property string pressedSourceKey: ""

                                        QQC2.ToolTip.visible: containsMouse && !dragStarted
                                        QQC2.ToolTip.text: i18n("Drag to reorder or nest")

                                        onPressed: function(mouse) {
                                            backend.selectedKey = row.nodeKey
                                            dragStarted = false
                                            pressedSourceKey = row.nodeKey
                                            pressRootPos = mapToItem(treePanel, mouse.x, mouse.y)
                                        }

                                        onPositionChanged: function(mouse) {
                                            if (!pressed) {
                                                return
                                            }
                                            const pos = mapToItem(treePanel, mouse.x, mouse.y)
                                            if (!dragStarted) {
                                                const dx = pos.x - pressRootPos.x
                                                const dy = pos.y - pressRootPos.y
                                                if (dx * dx + dy * dy < 25) {
                                                    return
                                                }
                                                dragStarted = true
                                                treePanel.dragSourceKey = pressedSourceKey
                                                treePanel.dragLabel = row.modelData.kind === "separator"
                                                    ? i18n("Separator")
                                                    : (row.modelData.label || (row.modelData.kind === "menu" ? i18n("Menu") : i18n("Action")))
                                            }
                                            treePanel.updateDragPosition(pos)
                                        }

                                        onReleased: function(mouse) {
                                            if (dragStarted) {
                                                treePanel.finishDrag()
                                            }
                                            dragStarted = false
                                            pressedSourceKey = ""
                                        }

                                        onCanceled: {
                                            if (dragStarted) {
                                                treePanel.resetDrag()
                                            }
                                            dragStarted = false
                                            pressedSourceKey = ""
                                        }
                                    }
                                }

                                QQC2.ToolButton {
                                    Layout.preferredWidth: 20
                                    Layout.preferredHeight: 24
                                    visible: row.modelData.kind === "menu"
                                    flat: true
                                    icon.name: row.modelData.collapsed ? "arrow-right" : "arrow-down"
                                    icon.width: 12
                                    icon.height: 12
                                    onClicked: backend.toggleCollapsed(row.nodeKey)

                                    QQC2.ToolTip.visible: hovered
                                    QQC2.ToolTip.text: row.modelData.collapsed ? i18n("Expand") : i18n("Collapse")
                                }

                                Item {
                                    visible: row.modelData.kind !== "menu"
                                    Layout.preferredWidth: 20
                                    Layout.preferredHeight: 1
                                }

                                Kirigami.Icon {
                                    Layout.preferredWidth: 16
                                    Layout.preferredHeight: 16
                                    source: row.modelData.kind === "menu"
                                        ? "folder-symbolic"
                                        : (row.modelData.kind === "action" ? "go-next" : "insert-horizontal-rule")
                                }

                                Item {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 60
                                    Layout.preferredHeight: 30

                                    QQC2.TextField {
                                        anchors.left: parent.left
                                        anchors.right: parent.right
                                        anchors.verticalCenter: parent.verticalCenter
                                        visible: row.modelData.kind !== "separator"
                                        text: row.modelData.label
                                        placeholderText: row.modelData.kind === "menu" ? i18n("Menu label") : i18n("Action label")
                                        selectByMouse: true
                                        onEditingFinished: backend.setNodeLabel(row.nodeKey, text)
                                    }

                                    RowLayout {
                                        anchors.left: parent.left
                                        anchors.right: parent.right
                                        anchors.verticalCenter: parent.verticalCenter
                                        visible: row.modelData.kind === "separator"
                                        spacing: 8

                                        Rectangle {
                                            Layout.fillWidth: true
                                            Layout.preferredHeight: 1
                                            color: Qt.rgba(Kirigami.Theme.textColor.r, Kirigami.Theme.textColor.g, Kirigami.Theme.textColor.b, 0.22)
                                        }

                                        QQC2.Label {
                                            text: i18n("Separator")
                                            color: Kirigami.Theme.disabledTextColor
                                            font: Kirigami.Theme.smallFont
                                        }

                                        Rectangle {
                                            Layout.fillWidth: true
                                            Layout.preferredHeight: 1
                                            color: Qt.rgba(Kirigami.Theme.textColor.r, Kirigami.Theme.textColor.g, Kirigami.Theme.textColor.b, 0.22)
                                        }
                                    }
                                }

                                // Inline standard KDE key-sequence recorder for actions.
                                Item {
                                    Layout.preferredWidth: treePanel.shortcutColumnWidth
                                    Layout.preferredHeight: 30

                                    KeySequenceItem {
                                        anchors.left: parent.left
                                        anchors.verticalCenter: parent.verticalCenter
                                        width: implicitWidth
                                        height: parent.height
                                        visible: row.modelData.kind === "action"
                                        keySequence: row.modelData.shortcut
                                        showClearButton: true
                                        showCancelButton: true
                                        multiKeyShortcutsAllowed: false
                                        patterns: ShortcutPattern.Modifier | ShortcutPattern.Key | ShortcutPattern.ModifierAndKey
                                        onKeySequenceModified: backend.setNodeShortcut(row.nodeKey, menuStore.shortcutToPortable(keySequence))
                                    }
                                }

                                // Dropdown with add menu/action/separator actions.
                                Item {
                                    Layout.preferredWidth: treePanel.addColumnWidth
                                    Layout.preferredHeight: 28

                                    QQC2.Button {
                                        id: addButton
                                        anchors.left: parent.left
                                        anchors.verticalCenter: parent.verticalCenter
                                        width: 52
                                        height: 28
                                        text: "▾"
                                        icon.name: "list-add"
                                        onClicked: rowAddMenu.popup(addButton, 0, addButton.height)

                                        QQC2.ToolTip.visible: hovered
                                        QQC2.ToolTip.text: i18n("Add menu, action or separator")
                                    }
                                }

                                Item {
                                    Layout.preferredWidth: treePanel.deleteColumnWidth
                                    Layout.preferredHeight: 26

                                    QQC2.ToolButton {
                                        anchors.centerIn: parent
                                        width: 28
                                        height: 26
                                        flat: true
                                        icon.name: "edit-delete"
                                        icon.width: 15
                                        icon.height: 15
                                        opacity: row.isSelected || rowHover.hovered ? 1.0 : 0.55
                                        onClicked: backend.deleteNode(row.nodeKey)

                                        QQC2.ToolTip.visible: hovered
                                        QQC2.ToolTip.text: i18n("Delete")
                                    }
                                }
                            }

                            QQC2.Menu {
                                id: rowAddMenu

                                QQC2.MenuItem {
                                    text: row.modelData.kind === "menu" ? i18n("Add submenu") : i18n("Add menu")
                                    icon.name: "folder-new"
                                    onTriggered: backend.insertNodeFor(row.nodeKey, "menu")
                                }
                                QQC2.MenuItem {
                                    text: i18n("Add action")
                                    icon.name: "list-add"
                                    onTriggered: backend.insertNodeFor(row.nodeKey, "action")
                                }
                                QQC2.MenuItem {
                                    text: i18n("Add separator")
                                    icon.name: "insert-horizontal-rule"
                                    enabled: row.modelData.kind === "menu" || row.modelData.depth > 0
                                    onTriggered: backend.insertNodeFor(row.nodeKey, "separator")
                                }
                            }

                            // Drop indicators.
                            Rectangle {
                                visible: treePanel.dragOverKey === row.nodeKey && treePanel.dragDropMode === "before"
                                anchors.left: parent.left
                                anchors.leftMargin: treePanel.rowLeftMargin(row.modelData.depth)
                                anchors.right: parent.right
                                anchors.rightMargin: 8
                                anchors.top: parent.top
                                height: 3
                                radius: 1.5
                                color: Kirigami.Theme.highlightColor
                                z: 10
                            }

                            Rectangle {
                                visible: treePanel.dragOverKey === row.nodeKey && treePanel.dragDropMode === "after"
                                anchors.left: parent.left
                                anchors.leftMargin: treePanel.rowLeftMargin(row.modelData.depth)
                                anchors.right: parent.right
                                anchors.rightMargin: 8
                                anchors.bottom: parent.bottom
                                height: 3
                                radius: 1.5
                                color: Kirigami.Theme.highlightColor
                                z: 10
                            }

                            Rectangle {
                                visible: treePanel.dragOverKey === row.nodeKey && treePanel.dragDropMode === "inside"
                                anchors.fill: parent
                                anchors.margins: 2
                                radius: 4
                                color: Qt.rgba(Kirigami.Theme.highlightColor.r, Kirigami.Theme.highlightColor.g, Kirigami.Theme.highlightColor.b, 0.10)
                                border.width: 1
                                border.color: Kirigami.Theme.highlightColor
                                z: 9
                            }
                        }
                    }

                    QQC2.Label {
                        anchors.centerIn: parent
                        width: Math.min(parent.width - 32, 360)
                        visible: treeList.count === 0
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.WordWrap
                        color: Kirigami.Theme.disabledTextColor
                        text: !backend.currentApp
                            ? i18n("Select or add an application first.")
                            : i18n("No menu entries yet. Use “Add to menu bar” below.")
                    }
                }

                // Root-level insert control.
                RowLayout {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 32
                    spacing: 8

                    QQC2.Button {
                        id: rootAddButton
                        text: i18n("Add to menu bar")
                        icon.name: "list-add"
                        enabled: !!backend.currentApp
                        onClicked: rootAddMenu.popup(rootAddButton, 0, rootAddButton.height)

                        QQC2.ToolTip.visible: hovered
                        QQC2.ToolTip.text: i18n("Add a top-level menu or action")
                    }

                    Item {
                        Layout.fillWidth: true
                    }
                }
            }

            QQC2.Menu {
                id: rootAddMenu

                QQC2.MenuItem {
                    text: i18n("Menu")
                    icon.name: "folder-new"
                    onTriggered: backend.insertNodeFor("", "menu")
                }
                QQC2.MenuItem {
                    text: i18n("Action")
                    icon.name: "list-add"
                    onTriggered: backend.insertNodeFor("", "action")
                }
            }

            // Drag ghost shown under the pointer while dragging a row.
            Rectangle {
                id: dragGhost
                z: 1000
                visible: treePanel.dragging
                width: Math.min(300, Math.max(160, ghostLabel.implicitWidth + 28))
                height: 32
                x: treePanel.dragPointer.x - width / 2
                y: treePanel.dragPointer.y - height / 2
                radius: 4
                color: Kirigami.Theme.backgroundColor
                border.width: 1
                border.color: Kirigami.Theme.highlightColor
                opacity: 0.95

                QQC2.Label {
                    id: ghostLabel
                    anchors.centerIn: parent
                    width: parent.width - 16
                    text: treePanel.dragLabel
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignHCenter
                }
            }
        }
    }
}
