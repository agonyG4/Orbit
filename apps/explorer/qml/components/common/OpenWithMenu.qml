import QtQuick 2.15
import QtQuick.Controls 2.15
import QtQuick.Layouts 1.15
import QtQuick.Window 2.15
import "../.."
import Astrea.Components 1.0 as ShellComponents
import Astrea.I18n 1.0 as AstreaI18n

Item {
    id: root
    anchors.fill: parent
    z: 1200
    visible: openWithWindow.visible

    property string targetPath: ""
    property string targetName: ""
    property string mimeText: ""
    property string errorText: ""
    property bool loading: false
    property bool targetIsDirectory: false
    property string pendingDefaultDesktopFile: ""
    readonly property bool windowsTarget: /\.(exe|msi)$/i.test(targetPath)
    property var protonChoices: []
    property bool wineAvailable: true
    property int gamemodeState: 0
    property int mangohudState: 0
    property int gamescopeState: 0

    function loadWindowsProfile() {
        var listing = AppState.windowsProtonVersions() || {}
        var choices = [{ label: "Default (automatic)", value: "" }]
        if (listing.wine !== false)
            choices.push({ label: "System Wine", value: "wine" })
        var versions = listing.versions || []
        for (var i = 0; i < versions.length; i++)
            choices.push({ label: versions[i].name, value: versions[i].name })
        var profile = AppState.windowsLaunchProfile(targetPath) || {}
        var saved = profile.proton || ""
        var index = -1
        for (var j = 0; j < choices.length; j++)
            if (choices[j].value === saved)
                index = j
        if (index < 0) {
            choices.push({ label: saved + " (not installed)", value: saved })
            index = choices.length - 1
        }
        protonChoices = choices
        protonBox.currentIndex = index
        argsField.text = profile.launch_args || ""
        fpsField.text = profile.fps_limit > 0 ? String(profile.fps_limit) : ""
        envField.text = profile.custom_env || ""
        gamemodeState = triFrom(profile.gamemode)
        mangohudState = triFrom(profile.mangohud)
        gamescopeState = triFrom(profile.gamescope)
    }

    function triFrom(value) {
        return value === true ? 1 : (value === false ? 2 : 0)
    }

    function triTo(state) {
        return state === 1 ? true : (state === 2 ? false : null)
    }

    function windowsProfileValue() {
        var choice = protonChoices[protonBox.currentIndex]
        return {
            proton: choice ? choice.value : "",
            launch_args: argsField.text.trim(),
            fps_limit: parseInt(fpsField.text) || 0,
            gamemode: triTo(gamemodeState),
            mangohud: triTo(mangohudState),
            gamescope: triTo(gamescopeState),
            custom_env: envField.text.trim()
        }
    }

    function saveWindowsProfile() {
        var failure = AppState.saveWindowsLaunchProfile(targetPath, windowsProfileValue())
        errorText = failure
        return failure === ""
    }

    function runWindows() {
        if (!saveWindowsProfile())
            return
        if (AppState.launchWindows(targetPath))
            closeMenu()
        else
            errorText = "Could not start the Windows launcher"
    }

    function openAt(x, y, path) {
        openForPath(path)
    }

    function openForPath(path) {
        targetPath = path || ""
        targetName = targetPath.split("/").pop()
        mimeText = ""
        errorText = ""
        targetIsDirectory = false
        pendingDefaultDesktopFile = ""
        appsModel.clear()
        loading = true
        if (windowsTarget)
            loadWindowsProfile()
        openWithWindow.show()
        openWithWindow.raise()
        openWithWindow.requestActivate()
        AppState.openWithApplications(targetPath)
    }

    function closeMenu() {
        openWithWindow.hide()
    }

    Connections {
        target: AppState
        function onOpenWithReady(path, applications) {
            if (path !== root.targetPath)
                return
            root.loading = false
            root.errorText = ""
            appsModel.clear()
            for (var i = 0; i < applications.length; i++) {
                var application = applications[i]
                appsModel.append({
                    item_type: "app",
                    name: application.name || application.id,
                    icon: application.icon || "application-x-executable",
                    icon_source: AppState.portalIconSource(
                        application.icon || "application-x-executable", 44, Screen.devicePixelRatio) || "",
                    desktop_id: application.id || "",
                    desktop_file: application.desktopFile || "",
                    is_default: application.isDefault === true
                })
            }
            if (applications.length > 0)
                appsModel.insert(0, { item_type: "section", title: "Recommended apps" })
        }
    }

    function setDefaultForApp(desktopFile) {
        if (!desktopFile)
            return
        pendingDefaultDesktopFile = desktopFile
        errorText = ""
        if (AppState.setDefaultOpenWith(root.targetPath, desktopFile))
            root.openForPath(root.targetPath)
        else
            errorText = "Could not change the default app"
    }

    ListModel {
        id: appsModel
        dynamicRoles: true
    }

    Window {
        id: openWithWindow
        title: root.targetIsDirectory ? ((AstreaI18n.I18n.messages && AstreaI18n.I18n.messages["apps.explorer.components.common.open_with_menu.title.open_folder"]) || "Open Folder") : ((AstreaI18n.I18n.messages && AstreaI18n.I18n.messages["apps.explorer.components.common.open_with_menu.title.open_with"]) || "Open With")
        width: 430
        height: Math.min(root.windowsTarget ? 900 : 720, Math.max(520, 220 + appsList.contentHeight + (root.windowsTarget ? 360 : 0)))
        color: Theme.bg
        flags: Qt.Window | Qt.Dialog

        onClosing: function(close) {
            close.accepted = false
            hide()
        }

        Rectangle {
            anchors.fill: parent
            color: Theme.bg
            border.width: 1
            border.color: Theme.border

            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 22
                spacing: 14

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 14

                    Rectangle {
                        Layout.preferredWidth: 52
                        Layout.preferredHeight: 52
                        radius: 10
                        color: Qt.rgba(1, 1, 1, 0.06)
                        border.width: 1
                        border.color: Qt.rgba(1, 1, 1, 0.08)

                        Text {
                            anchors.centerIn: parent
                            text: "↗"
                            color: Theme.accent
                            font.pixelSize: 26
                            font.weight: Font.Medium
                        }
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 2

                        Text {
                            Layout.fillWidth: true
                            text: root.targetIsDirectory ? ((AstreaI18n.I18n.messages && AstreaI18n.I18n.messages["apps.explorer.components.common.open_with_menu.title.open_folder"]) || "Open Folder") : ((AstreaI18n.I18n.messages && AstreaI18n.I18n.messages["apps.explorer.components.common.open_with_menu.title.open_with"]) || "Open With")
                            color: Theme.text
                            font.pixelSize: 20
                            font.weight: Font.DemiBold
                            elide: Text.ElideRight
                        }

                        Text {
                            Layout.fillWidth: true
                            text: root.targetName || root.targetPath
                            color: Theme.textSec
                            font.pixelSize: 13
                            elide: Text.ElideMiddle
                        }
                    }
                }

                Rectangle {
                    Layout.fillWidth: true
                    height: 1
                    color: Theme.border
                }

                Text {
                    Layout.fillWidth: true
                    text: root.loading
                        ? ((AstreaI18n.I18n.messages && AstreaI18n.I18n.messages["apps.explorer.components.common.open_with_menu.text.searching_compatible_apps"]) || "Searching for compatible apps...")
                        : root.errorText !== ""
                            ? root.errorText
                            : appsModel.count === 0
                                ? ((AstreaI18n.I18n.messages && AstreaI18n.I18n.messages["apps.explorer.components.common.open_with_menu.text.no_compatible_apps_for_file"]) || "No compatible app found for this file.")
                                : ((AstreaI18n.I18n.messages && AstreaI18n.I18n.messages["apps.explorer.components.common.open_with_menu.text.choose_app_to_open"]) || "Choose an app to open ") + (root.targetName || ((AstreaI18n.I18n.messages && AstreaI18n.I18n.messages["apps.explorer.components.common.open_with_menu.text.this_item"]) || "this item"))
                    color: root.errorText !== "" ? "#ff6b6b" : Theme.textSec
                    font.pixelSize: 13
                    wrapMode: Text.WordWrap
                }


                Rectangle {
                    id: windowsPanel
                    visible: root.windowsTarget
                    Layout.fillWidth: true
                    Layout.preferredHeight: visible ? windowsColumn.implicitHeight + 28 : 0
                    radius: 10
                    color: Qt.rgba(1, 1, 1, 0.045)
                    border.width: 1
                    border.color: Qt.rgba(1, 1, 1, 0.075)

                    component PanelLabel: Text {
                        color: Theme.textSec
                        font.pixelSize: 12
                        Layout.preferredWidth: 96
                    }

                    component PanelField: TextField {
                        Layout.fillWidth: true
                        implicitHeight: 32
                        color: Theme.text
                        placeholderTextColor: Theme.textTer
                        selectionColor: Theme.accent
                        font.pixelSize: 13
                        leftPadding: 10
                        rightPadding: 10
                        selectByMouse: true
                        background: Rectangle {
                            radius: 7
                            color: Qt.rgba(0, 0, 0, 0.22)
                            border.width: 1
                            border.color: parent.activeFocus ? Theme.accent : Qt.rgba(1, 1, 1, 0.10)
                        }
                    }

                    component TriChip: Rectangle {
                        id: chip
                        property string label: ""
                        property int state: 0
                        signal toggled()
                        Layout.fillWidth: true
                        implicitHeight: 32
                        radius: 7
                        color: state === 1 ? Qt.rgba(0.25, 0.55, 1.0, 0.20) : Qt.rgba(1, 1, 1, 0.06)
                        border.width: 1
                        border.color: state === 1 ? Qt.rgba(0.25, 0.55, 1.0, 0.45) : Qt.rgba(1, 1, 1, 0.10)
                        Text {
                            anchors.centerIn: parent
                            text: chip.label + ": " + (chip.state === 1 ? "On" : (chip.state === 2 ? "Off" : "Default"))
                            color: chip.state === 0 ? Theme.textSec : Theme.text
                            font.pixelSize: 11
                        }
                        MouseArea {
                            anchors.fill: parent
                            cursorShape: Qt.PointingHandCursor
                            onClicked: chip.toggled()
                        }
                    }

                    ColumnLayout {
                        id: windowsColumn
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.margins: 14
                        spacing: 10

                        Text {
                            text: "Windows compatibility"
                            color: Theme.text
                            font.pixelSize: 14
                            font.weight: Font.DemiBold
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            PanelLabel { text: "Proton version" }
                            ComboBox {
                                id: protonBox
                                Layout.fillWidth: true
                                implicitHeight: 32
                                model: root.protonChoices
                                textRole: "label"
                                font.pixelSize: 13
                                contentItem: Text {
                                    leftPadding: 10
                                    text: protonBox.displayText
                                    color: Theme.text
                                    font: protonBox.font
                                    verticalAlignment: Text.AlignVCenter
                                    elide: Text.ElideRight
                                }
                                background: Rectangle {
                                    radius: 7
                                    color: Qt.rgba(0, 0, 0, 0.22)
                                    border.width: 1
                                    border.color: protonBox.visualFocus ? Theme.accent : Qt.rgba(1, 1, 1, 0.10)
                                }
                                delegate: ItemDelegate {
                                    width: protonBox.width
                                    height: 30
                                    contentItem: Text {
                                        text: modelData.label
                                        color: Theme.text
                                        font.pixelSize: 13
                                        verticalAlignment: Text.AlignVCenter
                                        elide: Text.ElideRight
                                    }
                                    background: Rectangle {
                                        color: parent.highlighted ? Qt.rgba(0.25, 0.55, 1.0, 0.35) : "transparent"
                                    }
                                    highlighted: protonBox.highlightedIndex === index
                                }
                                popup: Popup {
                                    y: protonBox.height + 2
                                    width: protonBox.width
                                    implicitHeight: Math.min(contentItem.implicitHeight + 8, 240)
                                    padding: 4
                                    contentItem: ListView {
                                        clip: true
                                        implicitHeight: contentHeight
                                        model: protonBox.popup.visible ? protonBox.delegateModel : null
                                        currentIndex: protonBox.highlightedIndex
                                    }
                                    background: Rectangle {
                                        radius: 8
                                        color: Theme.bg
                                        border.width: 1
                                        border.color: Qt.rgba(1, 1, 1, 0.14)
                                    }
                                }
                            }
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            PanelLabel { text: "Launch options" }
                            PanelField {
                                id: argsField
                                placeholderText: "-windowed -skipintro"
                            }
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            PanelLabel { text: "FPS limit" }
                            PanelField {
                                id: fpsField
                                Layout.preferredWidth: 110
                                Layout.fillWidth: false
                                placeholderText: "Unlimited"
                                validator: IntValidator { bottom: 0; top: 1000 }
                                inputMethodHints: Qt.ImhDigitsOnly
                            }
                            Text {
                                Layout.fillWidth: true
                                text: "DXVK + MangoHud"
                                color: Theme.textTer
                                font.pixelSize: 11
                            }
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            PanelLabel { text: "Environment" }
                            PanelField {
                                id: envField
                                placeholderText: "KEY=value OTHER=value"
                            }
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            TriChip {
                                label: "GameMode"
                                state: root.gamemodeState
                                onToggled: root.gamemodeState = (root.gamemodeState + 1) % 3
                            }
                            TriChip {
                                label: "MangoHud"
                                state: root.mangohudState
                                onToggled: root.mangohudState = (root.mangohudState + 1) % 3
                            }
                            TriChip {
                                label: "Gamescope"
                                state: root.gamescopeState
                                onToggled: root.gamescopeState = (root.gamescopeState + 1) % 3
                            }
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            Text {
                                Layout.fillWidth: true
                                text: "Saved for this file; applies to double-click too."
                                color: Theme.textTer
                                font.pixelSize: 11
                                elide: Text.ElideRight
                            }
                            Rectangle {
                                Layout.preferredWidth: 72
                                Layout.preferredHeight: 32
                                radius: 8
                                color: Qt.rgba(1, 1, 1, saveMouse.containsMouse ? 0.12 : 0.07)
                                border.width: 1
                                border.color: Qt.rgba(1, 1, 1, 0.10)
                                Text { anchors.centerIn: parent; text: "Save"; color: Theme.text; font.pixelSize: 13 }
                                MouseArea {
                                    id: saveMouse
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: root.saveWindowsProfile()
                                }
                            }
                            Rectangle {
                                Layout.preferredWidth: 96
                                Layout.preferredHeight: 32
                                radius: 8
                                color: runMouse.containsMouse ? Qt.lighter(Theme.accent, 1.15) : Theme.accent
                                Text { anchors.centerIn: parent; text: "Save & Run"; color: "white"; font.pixelSize: 13; font.weight: Font.Medium }
                                MouseArea {
                                    id: runMouse
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: root.runWindows()
                                }
                            }
                        }
                    }
                }

                ListView {
                    id: appsList
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    spacing: 6
                    model: appsModel

                    delegate: Rectangle {
                        width: appsList.width
                        height: model.item_type === "section" ? 28 : 68
                        radius: model.item_type === "section" ? 0 : 8
                        color: model.item_type === "section"
                            ? "transparent"
                            : appMouse.containsMouse
                                ? Qt.rgba(1, 1, 1, 0.09)
                                : model.is_default
                                    ? Qt.rgba(0.25, 0.55, 1.0, 0.12)
                                    : Qt.rgba(1, 1, 1, 0.045)
                        border.width: model.item_type === "section" ? 0 : 1
                        border.color: model.item_type === "section"
                            ? "transparent"
                            : appMouse.containsMouse
                                ? Qt.rgba(0.25, 0.55, 1.0, 0.36)
                                : Qt.rgba(1, 1, 1, 0.075)

                        Behavior on color { ColorAnimation { duration: 80 } }
                        Behavior on border.color { ColorAnimation { duration: 80 } }

                        Text {
                            visible: model.item_type === "section"
                            anchors.left: parent.left
                            anchors.leftMargin: 20
                            anchors.verticalCenter: parent.verticalCenter
                            text: model.title || ""
                            color: Theme.text
                            font.pixelSize: 14
                            font.weight: Font.DemiBold
                            elide: Text.ElideRight
                        }

                        MouseArea {
                            id: appMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            enabled: model.item_type === "app" && !root.loading
                            onClicked: {
                                AppState.launchOpenWith(root.targetPath, model.desktop_file)
                                root.closeMenu()
                            }
                        }

                        RowLayout {
                            visible: model.item_type === "app"
                            anchors.fill: parent
                            anchors.leftMargin: 10
                            anchors.rightMargin: 14
                            spacing: 14

                            Rectangle {
                                Layout.preferredWidth: 44
                                Layout.preferredHeight: 44
                                radius: 8
                                color: Qt.rgba(1, 1, 1, 0.08)
                                border.width: 1
                                border.color: Qt.rgba(1, 1, 1, 0.08)

                                ShellComponents.AppIcon {
                                    anchors.fill: parent
                                    anchors.margins: 7
                                    entry: ({
                                        "name": model.name,
                                        "icon": model.icon,
                                        "iconSource": model.icon_source,
                                        "desktopId": model.desktop_id
                                    })
                                    fallbackRadius: 6
                                    fallbackColor: "#22FFFFFF"
                                    fallbackTextColor: Theme.text
                                }
                            }

                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 2

                                Text {
                                    Layout.fillWidth: true
                                    text: model.name
                                    color: Theme.text
                                    font.pixelSize: 15
                                    font.weight: Font.Medium
                                    elide: Text.ElideRight
                                }

                                Text {
                                    Layout.fillWidth: true
                                    text: model.desktop_id
                                    color: Theme.textTer
                                    font.pixelSize: 11
                                    elide: Text.ElideMiddle
                                }
                            }

                            Rectangle {
                                visible: model.item_type === "app" && !model.is_default
                                Layout.preferredHeight: 28
                                Layout.preferredWidth: setDefaultText.implicitWidth + 22
                                radius: 8
                                color: Qt.rgba(1, 1, 1, 0.06)
                                border.width: 1
                                border.color: Qt.rgba(1, 1, 1, 0.12)

                                Text {
                                    id: setDefaultText
                                    anchors.centerIn: parent
                                    text: ((AstreaI18n.I18n.messages && AstreaI18n.I18n.messages["apps.explorer.components.common.open_with_menu.label.set_as_default"]) || "Set as default")
                                    color: Theme.textSec
                                    font.pixelSize: 11
                                }

                                MouseArea {
                                    anchors.fill: parent
                                    enabled: true
                                    onClicked: root.setDefaultForApp(model.desktop_file)
                                }
                            }

                            Rectangle {
                                visible: model.item_type === "app" && model.is_default
                                Layout.preferredHeight: 28
                                Layout.preferredWidth: defaultText.implicitWidth + 20
                                radius: 8
                                color: Qt.rgba(0.25, 0.55, 1.0, 0.16)
                                border.width: 1
                                border.color: Qt.rgba(0.25, 0.55, 1.0, 0.28)

                                Text {
                                    id: defaultText
                                    anchors.centerIn: parent
                                    text: ((AstreaI18n.I18n.messages && AstreaI18n.I18n.messages["apps.explorer.components.common.open_with_menu.label.default"]) || "Default")
                                    color: "#9fd0ff"
                                    font.pixelSize: 11
                                    font.weight: Font.Medium
                                }
                            }
                        }
                    }
                }

                RowLayout {
                    Layout.fillWidth: true

                    Item { Layout.fillWidth: true }

                    Rectangle {
                        Layout.preferredWidth: 112
                        Layout.preferredHeight: 38
                        radius: 8
                        color: cancelMouse.containsMouse ? Qt.rgba(1, 1, 1, 0.10) : Qt.rgba(1, 1, 1, 0.06)
                        border.width: 1
                        border.color: Qt.rgba(1, 1, 1, 0.08)

                        Text {
                            anchors.centerIn: parent
                            text: ((AstreaI18n.I18n.messages && AstreaI18n.I18n.messages["apps.explorer.components.common.open_with_menu.label.cancel"]) || "Cancel")
                            color: Theme.text
                            font.pixelSize: 13
                        }

                        MouseArea {
                            id: cancelMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: root.closeMenu()
                        }
                    }
                }
            }
        }
    }

}
