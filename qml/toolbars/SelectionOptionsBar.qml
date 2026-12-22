import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../components" as C
import "../theme"

C.ContextRow {
    id: root
    objectName: "selectionOptionsBar"
    property var canvas
    property var palette
    property var textEditor
    signal moreRequested()
    property bool detailsOpen: false
    trailingWidth: moreButton.width+Theme.sm
    property bool fillTarget: false
    readonly property bool colorDialogOpen: customColor.visible
    readonly property bool imageSelected: canvas.selectionName === "Imagem"
    readonly property bool textSelected: canvas.selectionName === "Texto"
    readonly property bool contourEditable: !imageSelected && !textSelected
    readonly property bool fillEditable: ["Círculo","Elipse","Triângulo","Retângulo","Quadrado","Polígono","Setor circular","Ângulo reto"].indexOf(canvas.selectionName)>=0
    readonly property bool geometryEditable: ["Linha","Triângulo"].indexOf(canvas.selectionName)>=0
    readonly property bool popupOpen: lineStyle.popup.visible || fillMenu.popupOpen || customColor.visible || (textControls.item && textControls.item.popupOpen)
    readonly property var popupMenus: [fillMenu.popup,lineStyle.popup]
    signal exportRequested(bool svg)
    function chooseColor(fill) {
        fillTarget=fill
        customColor.choose(fill ? canvas.selectedFillColor : canvas.selectedBorderColor)
    }
    C.CustomColorDialog {
        id: customColor
        objectName: "selectionColorDialog"
        parent: root.Overlay.overlay
        onChosen: value => {
            if(!committed)return
            App.customPenColor=value
            if(root.fillTarget)root.canvas.setSelectedFillColor(value)
            else root.canvas.setSelectedColor(value)
        }
    }
    RowLayout {
        objectName: "selectionBorderPalette"
        visible: root.contourEditable
        spacing: 2
        Repeater {
            model: root.palette.paletteColors
            C.ColorButton {
                required property var modelData
                required property int index
                objectName: "selectionBorderColor_"+index
                implicitWidth: 30; implicitHeight: 32
                swatch: modelData
                selected: swatch.toString()===root.canvas.selectedBorderColor.toString()
                onClicked: root.canvas.setSelectedColor(swatch)
            }
        }
        C.IconButton { objectName: "selectionCustomBorderColor"; implicitWidth: 32; implicitHeight: 32; iconName: "plus"; label: qsTranslate("Scalar", "Cor personalizada do contorno"); onClicked: root.chooseColor(false) }
    }
    Text {
        visible: markerOpacity.visible
        text: qsTranslate("Scalar", "Opacidade · ")+Math.round(markerOpacity.value*100)+"%"
        color: Theme.secondary
        font.pixelSize: Theme.caption
    }
    C.ModernSlider {
        id: markerOpacity
        objectName: "selectedMarkerOpacity"
        visible: root.canvas.selectedMarkerOpacity >= 0
        implicitHeight: 32
        Layout.preferredWidth: 130
        from: .01
        to: 1
        value: root.canvas.selectedMarkerOpacity
        Accessible.name: qsTranslate("Scalar", "Opacidade · ")+Math.round(value*100)+"%"
        onPressedChanged: if (!pressed && visible) root.canvas.selectedMarkerOpacity=value
        onMoved: if (!pressed && visible) root.canvas.selectedMarkerOpacity=value
    }
    RowLayout {
        visible: root.contourEditable
        Text { text: root.width>=800 ? qsTranslate("Scalar", "Espessura") : "mm"; color: Theme.secondary; font.pixelSize: Theme.caption }
        C.Field {
            objectName: "selectedWidthField"
            implicitHeight: 32; Layout.preferredWidth: 68
            text: Theme.decimal(root.canvas.selectedWidth.toFixed(2))
            validator: DoubleValidator { bottom: .1; top: 20; locale: App.localeName }
            Accessible.name: qsTranslate("Scalar", "Espessura do contorno em milímetros")
            onEditingFinished: if(acceptableInput)root.canvas.setSelectedWidth(Theme.parseDecimal(text))
        }
    }
    C.SelectField {
        id: lineStyle
        objectName: "selectedLineStyle"
        Accessible.name: qsTranslate("Scalar", "Estilo do traçado")
        leftPadding: Theme.sm
        rightPadding: 32
        indicator: C.Icon { width: 16; height: 16; name: "chevron"; color: Theme.text; x: parent.width-width-Theme.sm; y: (parent.height-height)/2 }
        visible: root.contourEditable
        implicitHeight: 32
        Layout.preferredWidth: 112
        readonly property bool mixed: root.canvas.selectedCount > 1 && root.canvas.selectedPattern < 0
        model: [qsTranslate("Scalar", "Contínuo"), qsTranslate("Scalar", "Tracejado"), qsTranslate("Scalar", "Pontilhado")].concat(mixed ? [qsTranslate("Scalar", "Vários")] : [])
        currentIndex: mixed ? 3 : validIndex(root.canvas.selectedPattern)
        onActivated: index => root.canvas.setSelectedPattern(index)
    }
    C.ColorMenu {
        id: fillMenu; objectName: "selectionFillColor"
        visible: root.fillEditable
        label: root.width>=800 ? qsTranslate("Scalar", "Preenchimento") : ""; tooltip: qsTranslate("Scalar", "Cor do preenchimento"); colors: root.palette.paletteColors; currentColor: root.canvas.selectedFillColor
        onPicked: value => root.canvas.setSelectedFillColor(value)
        opacityEditable: true
        allowCustomColor: false
        opacityValue: root.canvas.selectedFill
        onOpacityPicked: value => root.canvas.setSelectedFill(value)
    }
    C.ActionButton { objectName: "cropImageButton"; implicitHeight: 32; visible: root.imageSelected; text: qsTranslate("Scalar", "Cortar imagem"); iconName: "crop"; onClicked: root.canvas.beginImageCrop() }
    C.ActionButton { implicitHeight: 32; visible: root.textSelected; text: qsTranslate("Scalar", "Editar texto / LaTeX"); onClicked: root.canvas.editSelectedText() }
    Loader { id: textControls; active: root.visible && root.textSelected; visible: active; sourceComponent: C.TextFormatControls { editor: root.textEditor; canvas: root.canvas } }
    C.IconButton { objectName: "duplicateSelectionButton"; implicitWidth: 32; implicitHeight: 32; iconName: "duplicate"; label: qsTranslate("Scalar", "Duplicar seleção"); onClicked: root.canvas.duplicateSelection() }
    C.IconButton { objectName: "deleteSelectionButton"; implicitWidth: 32; implicitHeight: 32; iconName: "trash"; label: qsTranslate("Scalar", "Excluir seleção (Delete)"); onClicked: root.canvas.deleteSelection() }
    C.ActionButton { id: moreButton; neutralChecked: true; parent: root; anchors.right: parent.right; objectName: "selectionMoreOptionsButton"; implicitHeight: 32; text: root.width>=800 ? qsTranslate("Scalar", "Mais opções") : root.width<300 ? "" : qsTranslate("Scalar", "Mais"); checked: root.detailsOpen; tooltip: qsTranslate("Scalar", "Propriedades no painel lateral"); iconName: "settings"; onClicked: root.moreRequested() }
}
