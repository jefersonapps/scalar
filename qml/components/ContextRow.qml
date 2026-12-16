import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../theme"

Item {
    id: root
    default property alias controls: row.data
    property alias spacing: row.spacing
    property real trailingWidth: 0
    readonly property bool overflowing: scroll.contentWidth>width-trailingWidth+.5
    implicitWidth: row.implicitWidth
    implicitHeight: 32
    data: [Flickable {
        id: scroll
        objectName: root.objectName+"Scroll"
        anchors.fill: parent
        anchors.leftMargin: root.overflowing ? 24 : 0
        anchors.rightMargin: root.trailingWidth+(root.overflowing ? 24 : 0)
        contentWidth: row.implicitWidth; contentHeight: height
        flickableDirection: Flickable.HorizontalFlick
        boundsBehavior: Flickable.StopAtBounds
        clip: true
        onContentWidthChanged: contentX=Math.min(contentX,Math.max(0,contentWidth-width))
        onWidthChanged: contentX=Math.min(contentX,Math.max(0,contentWidth-width))
        RowLayout { id: row; height: scroll.height; spacing: Theme.sm }
        WheelHandler {
            target: null
            acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
            onWheel: wheel => {
                if(!root.overflowing){wheel.accepted=false;return}
                const delta=wheel.pixelDelta.x || wheel.pixelDelta.y || (wheel.angleDelta.x || wheel.angleDelta.y)/120*48
                scroll.contentX=Math.max(0,Math.min(scroll.contentWidth-scroll.width,scroll.contentX-delta))
                wheel.accepted=true
            }
        }
    },
    IconButton { objectName: root.objectName+"Previous"; anchors.left: parent.left; implicitWidth: 24; implicitHeight: 32; padding: 4; height: parent.height; visible: root.overflowing; enabled: scroll.contentX>.5; iconName: "back"; label: qsTranslate("Scalar", "Opções anteriores"); onClicked: scroll.contentX=Math.max(0,scroll.contentX-scroll.width*.7) },
    IconButton { objectName: root.objectName+"Next"; anchors.right: parent.right; anchors.rightMargin: root.trailingWidth; implicitWidth: 24; implicitHeight: 32; padding: 4; height: parent.height; visible: root.overflowing; enabled: scroll.contentX+scroll.width<scroll.contentWidth-.5; iconName: "forward"; label: qsTranslate("Scalar", "Mais opções"); onClicked: scroll.contentX=Math.min(scroll.contentWidth-scroll.width,scroll.contentX+scroll.width*.7) }]
}
