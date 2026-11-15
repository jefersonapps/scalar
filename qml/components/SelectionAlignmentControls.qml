import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../theme"
RowLayout {
    id: root
    property var canvas
    property bool showReference: false
    property string reference: canvas && canvas.selectedCount>1 ? "selection" : "page"
    spacing: 2
    SelectField {
        visible: root.showReference && root.canvas.selectedCount>1
        implicitHeight: 32; Layout.preferredWidth: 120
        model: ["Seleção",App.pageInfinite ? "Área visível" : "Página"]
        currentIndex: root.reference==="page" ? 1 : 0
        onActivated: index => root.reference=index===1 ? "page" : "selection"
    }
    Repeater {
        model: [{id:"left",icon:"alignLeft",hint:"Alinhar à esquerda"},{id:"hcenter",icon:"alignHCenter",hint:"Centralizar horizontalmente"},{id:"right",icon:"alignRight",hint:"Alinhar à direita"},{id:"top",icon:"alignTop",hint:"Alinhar ao topo"},{id:"vcenter",icon:"alignVCenter",hint:"Centralizar verticalmente"},{id:"bottom",icon:"alignBottom",hint:"Alinhar à base"}]
        IconButton {
            required property var modelData
            objectName: "alignSelection_"+modelData.id
            iconName: modelData.icon; label: modelData.hint; compact: true
            implicitWidth: 32; implicitHeight: 32; Layout.minimumWidth: 32
            enabled: root.canvas && !root.canvas.imageCropping
            onClicked: root.canvas.alignSelection(modelData.id,root.reference)
        }
    }
}
