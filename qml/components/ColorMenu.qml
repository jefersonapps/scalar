import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../theme"

ActionButton {
    id: root
    property var colors: []
    property color currentColor: "#ffffff"
    property string label: qsTranslate("Scalar", "Cor")
    property bool allowCustomColor: true
    property bool opacityEditable: false
    property real opacityValue: 1
    readonly property bool popupOpen: menu.visible
    readonly property var popup: menu
    signal picked(color value)
    signal customRequested()
    signal opacityPicked(real value)
    implicitHeight: 32
    text: label
    checked: menu.visible
    neutralChecked: true
    Accessible.name: label || tooltip
    leftPadding: 28
    rightPadding: 24
    implicitWidth: contentItem.implicitWidth+Theme.xxl+24
    Rectangle { x: 10; anchors.verticalCenter: parent.verticalCenter; width: 14; height: 14; radius: 7; color: root.currentColor; border.color: Theme.border }
    Icon { anchors.right: parent.right; anchors.rightMargin: 8; anchors.verticalCenter: parent.verticalCenter; width: 12; height: 12; name: "chevron"; color: Theme.text }
    onClicked: menu.visible ? menu.close() : menu.open()
    onVisibleChanged: if(!visible)menu.close()
    Popup {
        id: menu
        y: root.height+Theme.xs
        width: 286
        margins: Theme.sm
        padding: Theme.md
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent
        background: Rectangle { radius: Theme.radiusMedium; color: Theme.surface; border.color: Theme.border }
        contentItem: ColumnLayout {
            spacing: Theme.sm
            ColorPicker { objectName: root.objectName+"Palette"; Layout.fillWidth: true; colors: root.colors; selectedColor: root.currentColor; onPicked: value => {root.picked(value);if(!root.opacityEditable)menu.close()} }
            Text { visible: root.opacityEditable; text: qsTranslate("Scalar", "Opacidade do preenchimento · ")+Math.round(opacitySlider.value*100)+"%"; color: Theme.secondary; font.pixelSize: Theme.caption }
            ModernSlider {
                id: opacitySlider
                objectName: root.objectName+"Opacity"
                visible: root.opacityEditable
                Layout.fillWidth: true
                from: 0; to: 1; stepSize: .01
                value: root.opacityValue
                Accessible.name: qsTranslate("Scalar", "Opacidade do preenchimento")
                onMoved: root.opacityPicked(value)
            }
            ActionButton { visible: root.allowCustomColor; text: qsTranslate("Scalar", "Cor personalizada"); Layout.fillWidth: true; implicitHeight: 32; onClicked: {menu.close();root.customRequested()} }
        }
    }
}
