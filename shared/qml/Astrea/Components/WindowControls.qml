pragma ComponentBehavior: Bound
import QtQuick 2.15
import QtQuick.Controls 2.15
import QtQuick.Window 2.15

Row {
    id: controls
    property var targetWindow: Window.window
    property url themeDirectory: Qt.resolvedUrl("assets/window-controls/MacTahoe-Dark/")
    property color focusColor: systemPalette.highlight
    readonly property bool maximized: targetWindow && targetWindow.visibility === Window.Maximized
    readonly property bool activeWindow: targetWindow && targetWindow.active
    spacing: 0

    function toggleMaximized() {
        if (!targetWindow)
            return
        if (maximized || targetWindow.visibility === Window.FullScreen)
            targetWindow.showNormal()
        else
            targetWindow.showMaximized()
    }

    SystemPalette { id: systemPalette }
    HoverHandler { id: groupHover }

    Repeater {
        model: [
            { name: "minimizeWindowButton", action: "minimize", label: qsTr("Minimize") },
            { name: "maximizeWindowButton", action: "maximize", label: qsTr("Maximize") },
            { name: "closeWindowButton", action: "close", label: qsTr("Close") }
        ]
        delegate: ToolButton {
            id: button
            required property var modelData
            required property int index
            readonly property bool restoreAction: index === 1 && controls.maximized
            readonly property string actionLabel: restoreAction ? qsTr("Restore") : modelData.label
            readonly property string assetAction: restoreAction ? "restore" : modelData.action
            readonly property bool revealSymbol: groupHover.hovered || visualFocus || down
            readonly property string assetState: (revealSymbol ? "hover-" : "")
                                                + (controls.activeWindow || restoreAction ? "active" : "inactive")
            objectName: modelData.name
            width: 22
            height: 28
            padding: 0
            enabled: !!controls.targetWindow
            focusPolicy: Qt.StrongFocus
            Accessible.name: actionLabel

            ControlToolTip {
                visible: button.hovered && !button.down
                text: button.actionLabel
            }

            background: Rectangle {
                anchors.centerIn: parent
                width: 20; height: 20
                radius: 10
                color: "transparent"
                border.width: button.visualFocus ? 1 : 0
                border.color: controls.focusColor
            }
            contentItem: Item {
                Image {
                    objectName: "windowControlArtwork"
                    anchors.centerIn: parent
                    width: 16; height: 16
                    sourceSize: Qt.size(width * Screen.devicePixelRatio, height * Screen.devicePixelRatio)
                    source: controls.themeDirectory + "assets/" + button.assetAction + "-" + button.assetState + ".svg"
                    fillMode: Image.PreserveAspectFit
                    opacity: button.down ? 0.65 : 1
                }
            }
            onClicked: {
                if (index === 0)
                    controls.targetWindow.showMinimized()
                else if (index === 1)
                    controls.toggleMaximized()
                else
                    controls.targetWindow.close()
            }
        }
    }
}
