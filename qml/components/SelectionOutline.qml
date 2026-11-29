import QtQuick
import QtQuick.Shapes
import "../theme"
Item {
    id: root
    property real dashOffset: 0
    readonly property bool animating: visible && width>0 && height>0 && !App.reducedEffects
    NumberAnimation on dashOffset {
        from: 0; to: 8; duration: 600
        loops: Animation.Infinite; running: root.animating
    }
    Shape {
        anchors.fill: parent
        layer.enabled: GraphicsInfo.api===GraphicsInfo.Software
        ShapePath {
            strokeColor: "white"; strokeWidth: 1; fillColor: "transparent"
            startX: .5; startY: .5
            PathLine { x: root.width-.5; y: .5 }
            PathLine { x: root.width-.5; y: root.height-.5 }
            PathLine { x: .5; y: root.height-.5 }
            PathLine { x: .5; y: .5 }
        }
        ShapePath {
            strokeColor: "#202020"; strokeWidth: 1; fillColor: "transparent"
            strokeStyle: ShapePath.DashLine; dashPattern: [4,4]; dashOffset: root.dashOffset
            startX: .5; startY: .5
            PathLine { x: root.width-.5; y: .5 }
            PathLine { x: root.width-.5; y: root.height-.5 }
            PathLine { x: .5; y: root.height-.5 }
            PathLine { x: .5; y: .5 }
        }
    }
}
