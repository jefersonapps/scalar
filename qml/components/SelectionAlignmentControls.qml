import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../theme"
RowLayout {
    id: root
    property var canvas
    property bool showReference: false
    property bool stretchButtons: false
    property string reference: canvas && canvas.selectedCount>1 ? "selection" : "page"
    spacing: 2
    Text { visible: root.showReference; text: qsTranslate("Scalar", "Alinhar em"); color: Theme.secondary; font.pixelSize: Theme.caption }
    SelectField {
        visible: root.showReference
        objectName: "alignmentReferenceSelector"
        Accessible.name: qsTranslate("Scalar", "Referência do alinhamento")
        implicitHeight: 32; Layout.preferredWidth: 148
        model: root.canvas && root.canvas.selectedCount>1 ? [qsTranslate("Scalar", "Entre objetos"),App.pageInfinite ? qsTranslate("Scalar", "Na área visível") : qsTranslate("Scalar", "Na página")] : [App.pageInfinite ? qsTranslate("Scalar", "Na área visível") : qsTranslate("Scalar", "Na página")]
        currentIndex: root.canvas && root.canvas.selectedCount>1 && root.reference==="page" ? 1 : 0
        onActivated: index => root.reference=root.canvas.selectedCount>1 && index===0 ? "selection" : "page"
    }
    Repeater {
        model: [{id:"left",icon:"alignLeft",hint:qsTranslate("Scalar", "Alinhar à esquerda")},{id:"hcenter",icon:"alignHCenter",hint:qsTranslate("Scalar", "Centralizar horizontalmente")},{id:"right",icon:"alignRight",hint:qsTranslate("Scalar", "Alinhar à direita")},{id:"top",icon:"alignTop",hint:qsTranslate("Scalar", "Alinhar ao topo")},{id:"vcenter",icon:"alignVCenter",hint:qsTranslate("Scalar", "Centralizar verticalmente")},{id:"bottom",icon:"alignBottom",hint:qsTranslate("Scalar", "Alinhar à base")}]
        IconButton {
            required property var modelData
            objectName: "alignSelection_"+modelData.id
            iconName: modelData.icon; label: modelData.hint; compact: true
            implicitWidth: 32; implicitHeight: root.stretchButtons ? 44 : 32; Layout.minimumWidth: 32; Layout.fillWidth: root.stretchButtons
            enabled: root.canvas && !root.canvas.imageCropping
            onClicked: root.canvas.alignSelection(modelData.id,root.reference)
        }
    }
}
