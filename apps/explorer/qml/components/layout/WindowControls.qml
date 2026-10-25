pragma ComponentBehavior: Bound
import QtQuick 2.15
import QtQuick.Controls 2.15
import QtQuick.Window 2.15

Row {
    id: controls
    property var targetWindow: Window.window
    property color symbolColor: "#292929"
    readonly property bool maximized: targetWindow && targetWindow.visibility === Window.Maximized
    spacing: 2

    function toggleMaximized() {
        if (!targetWindow)
            return
        if (maximized || targetWindow.visibility === Window.FullScreen)
            targetWindow.showNormal()
        else
            targetWindow.showMaximized()
    }

    Repeater {
        model: [
            { name: "minimizeWindowButton", label: qsTr("Minimize"), color: "#febc2e", symbol: "−" },
            { name: "maximizeWindowButton", label: qsTr("Maximize"), color: "#28c840", symbol: "+" },
            { name: "closeWindowButton", label: qsTr("Close"), color: "#ff5f57", symbol: "×" }
        ]
        delegate: ToolButton {
            id: button
            required property var modelData
            required property int index
            readonly property bool restoreAction: index === 1 && controls.maximized
            readonly property string actionLabel: restoreAction ? qsTr("Restore") : modelData.label
            objectName: modelData.name
            width: 26
            height: 32
            enabled: controls.targetWindow !== null
            focusPolicy: Qt.StrongFocus
            Accessible.name: actionLabel
            ToolTip.visible: hovered
            ToolTip.delay: 600
            ToolTip.text: actionLabel

            background: Item {
                Rectangle {
                    anchors.centerIn: parent
                    width: 14; height: 14
                    radius: 7
                    color: button.modelData.color
                    opacity: button.down ? 0.65 : (controls.targetWindow && controls.targetWindow.active ? 1 : 0.7)
                    border.width: button.visualFocus ? 2 : 1
                    border.color: button.visualFocus ? controls.symbolColor : Qt.rgba(0, 0, 0, 0.12)
                }
            }
            contentItem: Text {
                text: button.restoreAction ? "−" : button.modelData.symbol
                color: controls.symbolColor
                font.pixelSize: 13
                font.weight: Font.DemiBold
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
                visible: button.hovered || button.visualFocus || button.down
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
