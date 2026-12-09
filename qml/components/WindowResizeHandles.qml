import QtQuick

Item {
    id: root
    required property Window targetWindow
    readonly property int edgeSize: 4
    readonly property int cornerSize: 12

    Repeater {
        model: [Qt.TopEdge, Qt.BottomEdge, Qt.LeftEdge, Qt.RightEdge]

        MouseArea {
            required property int modelData
            readonly property bool horizontal: modelData === Qt.TopEdge || modelData === Qt.BottomEdge
            readonly property int corner: !horizontal ? 0
                : mouseX < root.cornerSize ? Qt.LeftEdge
                : mouseX >= width - root.cornerSize ? Qt.RightEdge : 0

            x: modelData === Qt.RightEdge ? root.width - width : 0
            y: horizontal ? (modelData === Qt.BottomEdge ? root.height - height : 0) : root.edgeSize
            width: horizontal ? root.width : root.edgeSize
            height: horizontal ? root.edgeSize : root.height - 2 * root.edgeSize
            hoverEnabled: true
            cursorShape: !horizontal ? Qt.SizeHorCursor : !corner ? Qt.SizeVerCursor
                : (modelData === Qt.TopEdge) === (corner === Qt.LeftEdge) ? Qt.SizeFDiagCursor : Qt.SizeBDiagCursor
            onPressed: mouse => { mouse.accepted = root.targetWindow.startSystemResize(modelData | corner) }
        }
    }
}
