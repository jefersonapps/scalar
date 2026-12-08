import QtQuick
import QtQuick.Controls
import "../theme"
ScrollBar {
    id: root
    orientation: Qt.Vertical
    policy: ScrollBar.AsNeeded
    implicitWidth: Theme.md
    padding: Theme.xs
    minimumSize: .06
    hoverEnabled: true
    z: 10
    contentItem: Rectangle {
        implicitWidth: Theme.xs
        implicitHeight: Theme.section
        radius: width/2
        color: root.pressed ? Theme.text : Theme.secondary
        opacity: root.size>=1 ? 0 : root.pressed || root.hovered ? .8 : root.active ? .5 : 0
        Behavior on opacity { NumberAnimation { duration: Theme.normal } }
    }
    background: Item {}
}
