import QtQuick
import QtQuick.Layouts
RowLayout {
    id: root
    property var canvas
    visible: canvas && canvas.selectedCount>=3 && !canvas.imageCropping
    spacing: 2
    Repeater {
        model: [{axis:"horizontal",icon:"distributeHorizontal",hint:"Distribuir com espaços iguais na horizontal"},{axis:"vertical",icon:"distributeVertical",hint:"Distribuir com espaços iguais na vertical"}]
        IconButton {
            required property var modelData
            objectName: "distributeSelection_"+modelData.axis
            iconName: modelData.icon; label: modelData.hint; compact: true
            implicitWidth: 32; implicitHeight: 32; Layout.minimumWidth: 32
            onClicked: root.canvas.distributeSelection(modelData.axis)
        }
    }
}
