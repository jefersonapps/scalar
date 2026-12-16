import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../components" as C
import "../theme"
Rectangle {
    id: root
    objectName: "toolOptionsBar"
    property var canvas
    readonly property bool textPopupOpen: (textControls.item && textControls.item.popupOpen) || inkMenu.popupOpen || lineStyle.popup.visible
    readonly property var popupMenus: [inkMenu.popup,lineStyle.popup]
    property var textEditor
    readonly property bool textContext: tool==="text" || (textEditor && textEditor.active) || (canvas.selectionName==="Texto" && canvas.selectedCount===1)
    property var palette
    readonly property string tool: canvas.tool
    readonly property bool marker: tool === "marker"
    readonly property bool shapes: ["line","circle","ellipse","triangle","rectangle"].indexOf(tool)>=0
    signal moreRequested()
    property bool detailsOpen: false
    property bool hasDetails: false
    readonly property bool strokeTool: !textContext && (tool === "pen" || marker || shapes || tool === "compass")
    readonly property bool ink: strokeTool
    readonly property bool geometry: tool === "ruler" || tool === "compass"
    readonly property real inkWidth: marker ? canvas.markerWidth : canvas.penWidth
    signal customColorRequested()
    implicitHeight: 32+Theme.sm*2
    color: "transparent"
    C.ContextRow {
            id: row
            trailingWidth: moreButton.visible ? moreButton.width+Theme.sm : 0
            x: Theme.sm; y: Theme.sm
            width: Math.max(0,root.width-Theme.sm)
            Text { id: toolName; visible: root.width>=800; text: root.textContext ? qsTranslate("Scalar", "Fonte") : ({fragment:qsTranslate("Scalar", "Recortar trecho"),pen:qsTranslate("Scalar", "Caneta"),marker:qsTranslate("Scalar", "Marcador"),eraser:qsTranslate("Scalar", "Borracha"),select:qsTranslate("Scalar", "Seleção"),hand:qsTranslate("Scalar", "Mover"),text:qsTranslate("Scalar", "Texto"),protractor:qsTranslate("Scalar", "Transferidor"),ruler:qsTranslate("Scalar", "Régua"),compass:qsTranslate("Scalar", "Compasso"),line:qsTranslate("Scalar", "Linha"),circle:qsTranslate("Scalar", "Círculo"),ellipse:qsTranslate("Scalar", "Elipse"),triangle:qsTranslate("Scalar", "Triângulo"),rectangle:qsTranslate("Scalar", "Retângulo")})[root.tool] || qsTranslate("Scalar", "Ferramenta"); font.pixelSize: Theme.caption; font.weight: Font.DemiBold; color: Theme.secondary }
            Rectangle { objectName: "toolNameSeparator"; visible: toolName.visible && !root.textContext; Layout.alignment: Qt.AlignVCenter; Layout.minimumWidth: 1; Layout.preferredWidth: 1; Layout.maximumWidth: 1; Layout.preferredHeight: 24; color: Theme.selectionBorder; opacity: .65 }
            Text { objectName: "fragmentToolHint"; clip: true; visible: root.tool==="fragment"; Layout.maximumWidth: Math.max(0,row.width-(toolName.visible?toolName.implicitWidth+Theme.sm*2+1:0)); elide: Text.ElideNone; text: root.canvas.interactionHint; color: Theme.secondary; font.pixelSize: Theme.caption }
            Text { visible: root.ink; text: qsTranslate("Scalar", "Espessura (mm)"); color: Theme.secondary; font.pixelSize: Theme.caption }
            C.ThicknessPresets { objectName: "toolbarThicknessPresets"; visible: root.ink && !root.shapes; values: root.marker ? [1, 5.75, 10.5, 15.25, 20] : [0.1, 0.4, 1.6, 2.3, 3]; value: root.inkWidth; onPicked: thickness => { if(root.marker)root.canvas.markerWidth=thickness;else root.canvas.penWidth=thickness;root.canvas.forceActiveFocus() } }
            C.Field { objectName: "shapeWidthField"; visible: root.ink && root.shapes; implicitHeight: 32; Layout.preferredWidth: 72; text: Theme.decimal(root.canvas.penWidth.toFixed(2)); validator: DoubleValidator { bottom: .1; top: 20; locale: App.localeName } Accessible.name: qsTranslate("Scalar", "Espessura do contorno em milímetros"); hoverEnabled: true; ToolTip.visible: hovered; ToolTip.text: qsTranslate("Scalar", "Espessura do contorno da forma, em milímetros."); ToolTip.delay: Theme.tooltipDelay; onEditingFinished: if(acceptableInput)root.canvas.penWidth=Theme.parseDecimal(text) }
            Text { visible: root.ink && !root.textContext && root.width>=1050; text: root.shapes ? qsTranslate("Scalar", "Cor do contorno") : qsTranslate("Scalar", "Cor"); color: Theme.secondary; font.pixelSize: Theme.caption }
            RowLayout {
                visible: root.ink && !root.textContext && root.width>=1050; spacing: 2
                Repeater {
                    model: root.palette.paletteColors
                    C.ColorButton { required property var modelData; required property int index; objectName: "toolbarInkColor_"+index; implicitWidth: 30; implicitHeight: 32; Layout.maximumHeight: 32; swatch: modelData; selected: Qt.colorEqual(root.palette.currentColor,swatch); onClicked: {root.palette.setColor(swatch);root.canvas.forceActiveFocus()} }
                }
                C.IconButton { implicitHeight: 32; Layout.maximumHeight: 32; objectName: "toolbarCustomColor"; iconName: "plus"; label: qsTranslate("Scalar", "Cor personalizada"); onClicked: root.customColorRequested() }
            }
            C.ColorMenu {
                id: inkMenu; objectName: "toolbarInkColorMenu"
                visible: root.ink && root.width<1050
                label: root.shapes ? qsTranslate("Scalar", "Cor") : root.width>=800 ? qsTranslate("Scalar", "Cor") : ""; tooltip: root.shapes ? qsTranslate("Scalar", "Cor do contorno da forma") : qsTranslate("Scalar", "Cor da ferramenta"); colors: root.palette.paletteColors; currentColor: root.palette.currentColor
                onPicked: value => {root.palette.setColor(value);root.canvas.forceActiveFocus()}
                onCustomRequested: root.customColorRequested()
            }
            Text { visible: root.strokeTool&&!root.marker; text: qsTranslate("Scalar", "Traçado"); color: Theme.secondary; font.pixelSize: Theme.caption }
            C.SelectField { id: lineStyle; implicitHeight: 32; Layout.maximumHeight: 32; objectName: "toolbarLineStyle"; Accessible.name: qsTranslate("Scalar", "Estilo do traçado"); leftPadding: Theme.sm; rightPadding: 32; indicator: C.Icon { width: 16; height: 16; name: "chevron"; color: Theme.text; x: parent.width-width-Theme.sm; y: (parent.height-height)/2 } visible: root.strokeTool&&!root.marker; Layout.preferredWidth: 112; model: [qsTranslate("Scalar", "Contínuo"),qsTranslate("Scalar", "Tracejado"),qsTranslate("Scalar", "Pontilhado")]; currentIndex: ["solid","dashed","dotted"].indexOf(root.shapes ? root.canvas.shapeLineStyle : root.canvas.penLineStyle); onActivated: index => {if(root.shapes)root.canvas.shapeLineStyle=["solid","dashed","dotted"][index];else root.canvas.penLineStyle=["solid","dashed","dotted"][index];root.canvas.forceActiveFocus()} }
            Text { visible: root.marker; text: qsTranslate("Scalar", "Opacidade · ")+Math.round(root.canvas.markerOpacity*100)+"%"; color: Theme.secondary; font.pixelSize: Theme.caption }
            C.ModernSlider { implicitHeight: 32; Layout.maximumHeight: 32; objectName: "toolbarMarkerOpacity"; visible: root.marker; Layout.preferredWidth: 130; from: .01; to: 1; value: root.canvas.markerOpacity; onMoved: root.canvas.markerOpacity=value }
            Text { visible: root.tool==="eraser"; text: qsTranslate("Scalar", "Raio · ")+Theme.decimal(root.canvas.eraserRadius.toFixed(1))+" mm"; color: Theme.secondary; font.pixelSize: Theme.caption }
            C.ModernSlider { implicitHeight: 32; Layout.maximumHeight: 32; objectName: "toolbarEraserRadius"; visible: root.tool==="eraser"; Layout.preferredWidth: 180; from: .5; to: 12; value: root.canvas.eraserRadius; onMoved: root.canvas.eraserRadius=value }
            Text { visible: root.tool==="protractor"; text: qsTranslate("Scalar", "Escala"); color: Theme.secondary; font.pixelSize: Theme.caption }
            C.ModernSlider { objectName: "protractorScale"; implicitHeight: 32; Layout.maximumHeight: 32; visible: root.tool==="protractor"; Layout.preferredWidth: 120; from: 20; to: 150; value: root.canvas.protractorRadius; onMoved: root.canvas.protractorRadius=value; Accessible.name: qsTranslate("Scalar", "Escala do transferidor") }
            C.ModernCheckBox { objectName: "protractorNumbers"; implicitHeight: 32; Layout.maximumHeight: 32; visible: root.tool==="protractor"; text: qsTranslate("Scalar", "Números"); checked: root.canvas.protractorNumbers; onToggled: root.canvas.protractorNumbers=checked }
            Text { visible: root.tool==="protractor"; text: qsTranslate("Scalar", "Ângulo (°)"); color: Theme.secondary; font.pixelSize: Theme.caption }
            C.Field { implicitHeight: 32; Layout.maximumHeight: 32; visible: root.tool==="protractor"; Layout.preferredWidth: 64; text: Theme.decimal(root.canvas.protractorAngle.toFixed(1)); validator: DoubleValidator { bottom: -360; top: 360; locale: App.localeName } onEditingFinished: if(acceptableInput)root.canvas.protractorAngle=Theme.parseDecimal(text) }
            Text { visible: root.geometry; text: root.tool==="compass" ? qsTranslate("Scalar", "Raio (mm)") : qsTranslate("Scalar", "Comprimento (mm)"); color: Theme.secondary; font.pixelSize: Theme.caption }
            C.Field { implicitHeight: 32; Layout.maximumHeight: 32; objectName: "toolbarGeometryMeasure"; enabled: root.tool!=="compass" || !root.canvas.compassLocked; visible: root.geometry; Layout.preferredWidth: 72; text: root.tool==="compass" ? Theme.decimal(root.canvas.compassRadius.toFixed(1)) : Theme.decimal(root.canvas.rulerLength.toFixed(1)); validator: DoubleValidator { bottom: root.tool==="compass" ? 1 : 20; top: 500; locale: App.localeName } onEditingFinished: if(acceptableInput){if(root.tool==="compass")root.canvas.compassRadius=Theme.parseDecimal(text);else root.canvas.rulerLength=Theme.parseDecimal(text)} }
            Text { visible: root.tool==="ruler"; text: qsTranslate("Scalar", "Ângulo (°)"); color: Theme.secondary; font.pixelSize: Theme.caption }
            C.Field { objectName: "rulerAngleField"; implicitHeight: 32; Layout.maximumHeight: 32; visible: root.tool==="ruler"; Layout.preferredWidth: 72; text: Theme.decimal((Number(root.canvas.rulerGeometry.displayAngle.toFixed(1))%360).toFixed(1)); validator: DoubleValidator { bottom: 0; top: 360; locale: App.localeName } onEditingFinished: if(acceptableInput)root.canvas.rulerAngle=-Theme.parseDecimal(text) }
            C.ActionButton { objectName: "applyImageCropButton"; iconName: "check"; visible: root.canvas.imageCropping; text: qsTranslate("Scalar", "Aplicar recorte"); implicitHeight: 32; onClicked: root.canvas.applyImageCrop() }
            C.ActionButton { objectName: "cancelImageCropButton"; iconName: "close"; visible: root.canvas.imageCropping; text: qsTranslate("Scalar", "Cancelar"); implicitHeight: 32; onClicked: root.canvas.cancelImageCrop() }
            Text { clip: true; Layout.maximumWidth: Math.min(600,row.width); elide: Text.ElideNone; visible: root.tool==="select" && !root.textContext && !root.canvas.selectedCount; text: qsTranslate("Scalar", "Arraste para selecionar · Shift para adicionar · da direita para a esquerda inclui contato parcial"); color: Theme.secondary; font.pixelSize: Theme.caption }
            Text { visible: root.tool==="hand"; text: qsTranslate("Scalar", "Arraste para mover o quadro"); color: Theme.secondary; font.pixelSize: Theme.caption }
            C.ActionButton { id: moreButton; neutralChecked: true; parent: row; anchors.right: parent.right; objectName: "toolMoreOptionsButton"; checked: root.detailsOpen; implicitHeight: 32; visible: root.hasDetails; text: root.width>=800 ? qsTranslate("Scalar", "Mais opções") : root.width<300 ? "" : qsTranslate("Scalar", "Mais"); iconName: "settings"; onClicked: root.moreRequested() }
            Loader {
                id: textControls
                active: root.textContext && root.visible
                visible: active
                sourceComponent: C.TextFormatControls { editor: root.textEditor; canvas: root.canvas }
            }

        }
}
