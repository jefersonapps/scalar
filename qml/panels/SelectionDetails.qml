import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../components" as C
import "../theme"

Item {
    id: root
    objectName: "selectionDetails"
    required property var canvas
    readonly property bool popupOpen: alignmentReferenceField.popup.visible
    property string alignmentReference: canvas.selectedCount>1 ? "selection" : "page"
    signal exportRequested(bool svg)
    ScrollView {
        id: scroll
        objectName: "selectionDetailsScroll"
        anchors.top: parent.top; anchors.left: parent.left; anchors.right: parent.right
        anchors.bottom: exportFooter.top; anchors.bottomMargin: Theme.md
        contentWidth: availableWidth
        clip: true
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
        ColumnLayout {
            width: scroll.availableWidth
            spacing: Theme.md
            Text { text: root.canvas.selectedCount ? qsTranslate("Scalar", root.canvas.selectionName) : qsTranslate("Scalar", "Selecione objetos para editar suas propriedades."); Layout.fillWidth: true; wrapMode: Text.WordWrap; color: Theme.secondary; font.pixelSize: Theme.body }
            C.PropertySection {
                visible: root.canvas.selectedCount>0
                Layout.fillWidth: true
                title: root.canvas.selectedCount>=3 ? qsTranslate("Scalar", "Alinhamento e distribuição") : qsTranslate("Scalar", "Alinhamento")
                RowLayout {
                    Layout.fillWidth: true
                    Text { text: qsTranslate("Scalar", "Alinhar em"); color: Theme.secondary; font.pixelSize: Theme.caption }
                    C.SelectField {
                        id: alignmentReferenceField
                        objectName: "detailsAlignmentReference"
                        Layout.fillWidth: true
                        model: root.canvas.selectedCount>1 ? [qsTranslate("Scalar", "Entre objetos"),App.pageInfinite ? qsTranslate("Scalar", "Na área visível") : qsTranslate("Scalar", "Na página")] : [App.pageInfinite ? qsTranslate("Scalar", "Na área visível") : qsTranslate("Scalar", "Na página")]
                        currentIndex: root.canvas.selectedCount>1 && root.alignmentReference==="page" ? 1 : 0
                        onActivated: index => root.alignmentReference=root.canvas.selectedCount>1 && index===0 ? "selection" : "page"
                    }
                }
                C.SelectionAlignmentControls { objectName: "detailsAlignmentControls"; Layout.fillWidth: true; canvas: root.canvas; reference: root.alignmentReference; stretchButtons: true }
                C.SelectionDistributionControls { Layout.fillWidth: true; canvas: root.canvas; showLabels: true }
            }
            C.PropertySection {
                visible: root.canvas.selectedCount>0
                Layout.fillWidth: true; title: qsTranslate("Scalar", "Camadas")
                RowLayout {
                    Layout.fillWidth: true
                    C.ActionButton { objectName: "moveLayerForwardButton"; Layout.fillWidth: true; text: qsTranslate("Scalar", "À frente"); iconName: "layerUp"; tooltip: qsTranslate("Scalar", "Mover para frente (Ctrl + seta para cima)"); onClicked: root.canvas.moveSelectionLayer(true) }
                    C.ActionButton { objectName: "moveLayerBackwardButton"; Layout.fillWidth: true; text: qsTranslate("Scalar", "Atrás"); iconName: "layerDown"; tooltip: qsTranslate("Scalar", "Mover para trás (Ctrl + seta para baixo)"); onClicked: root.canvas.moveSelectionLayer(false) }
                }
            }
            C.PropertySection {
                visible: root.canvas.selectedCount>0 && root.canvas.selectionName!=="Imagem" && root.canvas.selectionName!=="Texto" && root.canvas.selectedPattern>0
                Layout.fillWidth: true; title: qsTranslate("Scalar", "Ajustes do traçado")
                PatternSettings { canvas: root.canvas; forSelection: true; Layout.fillWidth: true }
            }
            C.PropertySection {
                visible: ["Círculo","Elipse","Triângulo","Retângulo","Quadrado","Polígono","Setor circular","Ângulo reto"].indexOf(root.canvas.selectionName)>=0
                Layout.fillWidth: true; title: qsTranslate("Scalar", "Preenchimento")
                Text { text: qsTranslate("Scalar", "Opacidade · ")+Math.round(root.canvas.selectedFill*100)+"%"; Layout.fillWidth: true; color: Theme.secondary; font.pixelSize: Theme.caption }
                C.ModernSlider { objectName: "selectedFillOpacity"; Layout.fillWidth: true; from: 0; to: 1; value: root.canvas.selectedFill; onPressedChanged: if(!pressed)root.canvas.setSelectedFill(value) }
                C.ModernCheckBox { objectName: "showSectorAngleToggle"; visible: root.canvas.selectionName==="Setor circular"; text: qsTranslate("Scalar", "Mostrar ângulo"); checked: root.canvas.selectedShowAngle; onToggled: root.canvas.selectedShowAngle=checked }
            }
            C.ActionButton { objectName: "recognizeSelectionButton"; visible: root.canvas.selectionName==="Traço"; Layout.fillWidth: true; text: qsTranslate("Scalar", "Reconhecer forma"); onClicked: root.canvas.recognizeSelection() }
            C.PropertySection {
                visible: ["Linha","Triângulo"].indexOf(root.canvas.selectionName)>=0
                Layout.fillWidth: true; title: qsTranslate("Scalar", "Construções geométricas")
                Repeater {
                    model: root.canvas.selectionName==="Linha" ? [{key:"parallel",label:qsTranslate("Scalar", "Paralela")},{key:"perpendicular",label:qsTranslate("Scalar", "Perpendicular")},{key:"bisector",label:qsTranslate("Scalar", "Mediatriz")}] : [{key:"incircle",label:qsTranslate("Scalar", "Circunferência inscrita")},{key:"circumcircle",label:qsTranslate("Scalar", "Circunferência circunscrita")}]
                    C.ActionButton { required property var modelData; objectName: "construct_"+modelData.key; Layout.fillWidth: true; text: modelData.label; onClicked: root.canvas.constructFromSelection(modelData.key) }
                }
            }
        }
    }
    C.PropertySection {
        id: exportFooter
        objectName: "selectionExportFooter"
        anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom
        title: qsTranslate("Scalar", "Exportar seleção")
        enabled: root.canvas.selectedCount>0 && !App.exporting
        RowLayout {
            Layout.fillWidth: true
            C.ActionButton { objectName: "exportSelectionPdfButton"; Layout.fillWidth: true; text: "PDF"; iconName: "pdfExport"; onClicked: root.exportRequested(false) }
            C.ActionButton { objectName: "exportSelectionSvgButton"; Layout.fillWidth: true; text: "SVG"; onClicked: root.exportRequested(true) }
        }
    }
}
