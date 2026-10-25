pragma ComponentBehavior: Bound
import QtQuick 2.15
import QtQuick.Window 2.15

Item {
    id: handles
    property var targetWindow: Window.window
    readonly property int edgeSize: 4
    readonly property int cornerSize: 10
    enabled: targetWindow !== null && targetWindow.visibility === Window.Windowed

    Repeater {
        model: [Qt.TopEdge, Qt.BottomEdge, Qt.LeftEdge, Qt.RightEdge,
                Qt.TopEdge | Qt.LeftEdge, Qt.TopEdge | Qt.RightEdge,
                Qt.BottomEdge | Qt.LeftEdge, Qt.BottomEdge | Qt.RightEdge]
        delegate: MouseArea {
            required property int modelData
            readonly property int edges: modelData
            readonly property bool leftEdge: (edges & Qt.LeftEdge) !== 0
            readonly property bool rightEdge: (edges & Qt.RightEdge) !== 0
            readonly property bool topEdge: (edges & Qt.TopEdge) !== 0
            readonly property bool bottomEdge: (edges & Qt.BottomEdge) !== 0
            readonly property bool corner: (leftEdge || rightEdge) && (topEdge || bottomEdge)
            x: leftEdge ? 0 : rightEdge ? handles.width - width : handles.cornerSize
            y: topEdge ? 0 : bottomEdge ? handles.height - height : handles.cornerSize
            width: corner ? handles.cornerSize : (leftEdge || rightEdge) ? handles.edgeSize : handles.width - 2 * handles.cornerSize
            height: corner ? handles.cornerSize : (topEdge || bottomEdge) ? handles.edgeSize : handles.height - 2 * handles.cornerSize
            acceptedButtons: Qt.LeftButton
            cursorShape: corner ? (leftEdge === topEdge ? Qt.SizeFDiagCursor : Qt.SizeBDiagCursor)
                                : (leftEdge || rightEdge) ? Qt.SizeHorCursor : Qt.SizeVerCursor
            onPressed: function(mouse) {
                mouse.accepted = handles.targetWindow.startSystemResize(edges)
            }
        }
    }
}
