import QtQuick
import QtQuick.Layouts
import "../theme"
RowLayout {
    id: root
    property var canvas
    property bool showLabels: false
    visible: canvas && canvas.selectedCount>=3 && !canvas.imageCropping
    spacing: 2
    Repeater {
        model: [{axis:"horizontal",icon:"distributeHorizontal",hint:qsTranslate("Scalar", "Distribuir com espaços iguais na horizontal")},{axis:"vertical",icon:"distributeVertical",hint:qsTranslate("Scalar", "Distribuir com espaços iguais na vertical")}]
        IconButton {
            required property var modelData
            objectName: "distributeSelection_"+modelData.axis
            iconName: modelData.icon; label: modelData.hint; compact: true
            implicitWidth: root.showLabels ? 120 : 32; implicitHeight: root.showLabels ? 44 : 32; Layout.minimumWidth: 32; Layout.fillWidth: root.showLabels
            padding: root.showLabels ? 8 : 4
            contentItem: RowLayout {
                spacing: Theme.sm
                Icon { name: modelData.icon; color: Theme.text; Layout.preferredWidth: 18; Layout.preferredHeight: 18; Layout.alignment: Qt.AlignHCenter }
                Text { clip: true; Layout.minimumWidth: 0; visible: root.showLabels; text: modelData.axis==="horizontal" ? "Horizontal" : "Vertical"; color: Theme.text; font.pixelSize: Theme.caption; Layout.fillWidth: true; elide: Text.ElideNone; verticalAlignment: Text.AlignVCenter }
            }
            onClicked: root.canvas.distributeSelection(modelData.axis)
        }
    }
}
