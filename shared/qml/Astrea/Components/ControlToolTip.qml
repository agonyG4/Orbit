import QtQuick
import QtQuick.Controls as Controls
import "." as Components

Controls.ToolTip {
    id: root

    delay: 600
    leftPadding: 10
    rightPadding: 10
    topPadding: 6
    bottomPadding: 6
    margins: 6
    x: parent ? (parent.width - width) / 2 : 0
    y: parent ? parent.height + 6 : 0
    implicitWidth: contentItem.implicitWidth + leftPadding + rightPadding
    implicitHeight: contentItem.implicitHeight + topPadding + bottomPadding

    // Match the tooltip material and typography used by Eclipse Settings.
    background: Rectangle {
        radius: Components.Theme.controlRadius
        color: Components.Theme.popupBg
        border.width: 1
        border.color: Components.Theme.cardBorder
    }

    contentItem: Text {
        text: root.text
        color: Components.Theme.textPrimary
        font.family: Components.Theme.fontFamily
        font.pixelSize: Components.Theme.fontSizeLarge
        font.weight: Components.Theme.fontWeightMedium
    }
}
