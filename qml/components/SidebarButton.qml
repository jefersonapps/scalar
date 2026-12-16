import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../theme"
AbstractButton {
    id: root
    property string iconName: ""
    property color iconColor: selected ? Theme.text : Theme.secondary
    property bool selected: false
    property bool dropHighlighted: false
    property color dropColor: Theme.accent
    property int depth: 0
    property bool expandable: false
    property bool expanded: false
    property real indicatorOffset: 0
    signal expansionRequested()
    function animateIndicator(entering,direction) {
        indicatorAnimation.stop()
        indicatorAnimation.entering=entering
        indicatorAnimation.direction=direction
        if(App.reducedEffects){indicator.opacity=selected?1:0;indicatorOffset=0;return}
        indicatorAnimation.start()
    }
    onSelectedChanged: {
        indicatorAnimation.stop()
        indicator.opacity=selected?1:0
        indicatorOffset=0
    }
    implicitHeight: Theme.controlHeight
    leftPadding: Theme.panelPadding + Math.min(depth,4)*Theme.groupGap
    rightPadding: Theme.panelPadding
    topPadding: Theme.xs
    bottomPadding: Theme.xs
    hoverEnabled: true
    Accessible.name: text
    background: Rectangle {
        clip: true
        radius: Theme.radiusSmall
        // Keep the transition opaque: interpolating transparent black with a
        // light selection color produces a dark flash halfway through.
        color: root.down ? Theme.pressed : root.selected || root.hovered ? Theme.hover : Theme.surface
        border.width: root.dropHighlighted || root.selected || root.visualFocus ? Theme.hairline : 0
        border.color: root.dropHighlighted ? root.dropColor : root.visualFocus ? Theme.accent : Theme.border
        Behavior on color { enabled: !App.reducedEffects; ColorAnimation { duration: Theme.fast } }
        Rectangle {
            id: indicator
            objectName: "sidebarSelectionIndicator"
            opacity: root.selected ? 1 : 0
            anchors.left: parent.left; anchors.leftMargin: Theme.xs
            y: (root.height-height)/2 + root.indicatorOffset
            width: Theme.focusBorder; height: Theme.lg; radius: width/2
            color: Theme.accent
        }
    }
    ParallelAnimation {
        id: indicatorAnimation
        property bool entering: true
        property int direction: 1
        NumberAnimation { target: root; property: "indicatorOffset"; from: indicatorAnimation.entering ? -indicatorAnimation.direction*10 : 0; to: indicatorAnimation.entering ? 0 : indicatorAnimation.direction*10; duration: App.reducedEffects ? 0 : 180; easing.type: Easing.OutCubic }
        NumberAnimation { target: indicator; property: "opacity"; from: indicatorAnimation.entering ? 0 : 1; to: indicatorAnimation.entering ? 1 : 0; duration: App.reducedEffects ? 0 : 180; easing.type: Easing.OutCubic }
    }
    contentItem: RowLayout {
        spacing: Theme.groupGap
        Icon { name: root.iconName; color: root.iconColor; width: Theme.heading; height: Theme.heading }
        Text { clip: true; Layout.minimumWidth: 0;
            Layout.fillWidth: true
            text: root.text; elide: Text.ElideNone
            color: Theme.text; font.pixelSize: Theme.body
            font.weight: root.selected ? Font.DemiBold : Font.Normal
        }
        IconButton {
            visible: root.expandable
            implicitWidth: Theme.xl; implicitHeight: Theme.xl
            iconName: root.expanded ? "minus" : "plus"
            label: root.expanded ? qsTranslate("Scalar", "Recolher subpastas") : qsTranslate("Scalar", "Mostrar subpastas")
            onClicked: root.expansionRequested()
        }
    }
}
