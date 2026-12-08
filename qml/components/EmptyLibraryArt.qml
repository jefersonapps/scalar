import QtQuick
import "../theme"
Item {
    id: root
    property bool searching: false
    implicitWidth: 300
    implicitHeight: 180
    Item {
        width: 300; height: 180
        anchors.centerIn: parent
        scale: Math.min(root.width/width,root.height/height)
        Repeater {
            model: [
                {icon:"ruler",color:"#b98a38"},
                {icon:"shapes",color:"#9765c5"},
                {icon:root.searching ? "search" : "pen",color:"#268fb5"},
                {icon:"marker",color:"#3ca889"},
                {icon:"compass",color:"#ce7284"}
            ]
            Rectangle {
                id: card
                required property var modelData
                required property int index
                property real floatOffset: 0
                readonly property int distance: Math.abs(index-2)
                x: 114+(index-2)*34
                y: 26+distance*10+floatOffset
                z: 3-distance
                width: 72; height: 112; radius: Theme.radiusMedium
                rotation: (index-2)*15
                transformOrigin: Item.Bottom
                color: Theme.surface
                border.color: index===2 ? Qt.rgba(Theme.accent.r,Theme.accent.g,Theme.accent.b,.5) : Theme.border
                antialiasing: true
                Rectangle {
                    anchors.fill: parent; anchors.margins: Theme.hairline
                    radius: parent.radius-Theme.hairline
                    color: card.modelData.color; opacity: Theme.dark ? .07 : .045
                }
                Icon {
                    anchors.horizontalCenter: parent.horizontalCenter
                    y: 22; width: 38; height: 38
                    name: card.modelData.icon; color: card.modelData.color
                }
                Rectangle {
                    anchors.horizontalCenter: parent.horizontalCenter
                    y: 78; width: 32; height: 3; radius: height/2
                    color: card.modelData.color; opacity: .45
                }
                Rectangle {
                    anchors.horizontalCenter: parent.horizontalCenter
                    y: 88; width: 20; height: 3; radius: height/2
                    color: card.modelData.color; opacity: .2
                }
                SequentialAnimation on floatOffset {
                    running: root.visible && !App.reducedEffects
                    loops: Animation.Infinite
                    NumberAnimation { from: 0; to: -5; duration: 1800+card.index*160; easing.type: Easing.InOutSine }
                    NumberAnimation { from: -5; to: 0; duration: 1800+card.index*160; easing.type: Easing.InOutSine }
                    onRunningChanged: if(!running)card.floatOffset=0
                }
            }
        }
    }
}
