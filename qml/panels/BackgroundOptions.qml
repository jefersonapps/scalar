import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../components" as C
import "../theme"
Item {
    id: root
    objectName: "backgroundOptions"
    readonly property bool colorDialogOpen: customColor.visible
    property bool expanded: false
    readonly property bool opened: expanded
    readonly property bool popupOpen: colorDialogOpen || popupMenus.some(menu => menu.visible)
    readonly property var popupMenus: [pagePreset.popup,gridPreset.popup,gridType.popup,arrangement.popup]
    signal openRequested()
    signal closeRequested()
    function open() { initialize();openRequested() }
    function close() { closeRequested() }
    property string colorTarget: "color"
    C.CustomColorDialog { id: customColor; objectName: "backgroundColorDialog"; parent: root.Overlay.overlay; onChosen: value => root.change(root.colorTarget,value.toString()); onPreviewed: value => root.change(root.colorTarget,value.toString()) }
    property var draft: ({})
    signal pageSizeChanged()
    function applyPageSize(landscape) {
        if(pagePreset.currentIndex===2 && (!pageWidth.acceptableInput || !pageHeight.acceptableInput))return
        if(App.setPageSize(["A4","Carta","Personalizado","Infinito"][pagePreset.currentIndex],Theme.parseDecimal(pageWidth.text),Theme.parseDecimal(pageHeight.text),landscape)){
            pageWidth.text=Theme.decimal(App.pageWidth.toFixed(2));pageHeight.text=Theme.decimal(App.pageHeight.toFixed(2))
            root.pageSizeChanged()
        }
    }
    function change(key, value) { const next = Object.assign({}, draft); next[key] = value; draft = next; applyLive() }
    function applyLive() { if(App.validBackground(draft)) App.setBackground(draft) }
    function chooseGrid(index) {
        if(index < 0 || index >= App.gridPresets.length) return
        const preset = App.gridPresets[index]
        draft = Object.assign({},draft,{gridType:preset.gridType,spacingX:preset.spacingX,spacingY:preset.spacingY})
        applyLive()
    }
    function initialize() {
        draft=Object.assign({},App.background)
        const w=Math.min(App.pageWidth,App.pageHeight),h=Math.max(App.pageWidth,App.pageHeight)
        pagePreset.currentIndex=App.pageInfinite ? 3 : Math.abs(w-210)<0.01 && Math.abs(h-297)<0.01 ? 0 : Math.abs(w-215.9)<0.01 && Math.abs(h-279.4)<0.01 ? 1 : 2
        pageWidth.text=Theme.decimal(App.pageWidth.toFixed(2));pageHeight.text=Theme.decimal(App.pageHeight.toFixed(2))
    }
    ScrollView {
        anchors.fill: parent
        id: backgroundScroll
        contentWidth: availableWidth
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
        clip: true
        ColumnLayout {
        id: form
        width: backgroundScroll.availableWidth
        spacing: Theme.controlGap
        Text { text: qsTranslate("Scalar", "Fundo e grade"); color: Theme.text; font.pixelSize: Theme.body; font.weight: Font.DemiBold }
        Text { text: qsTranslate("Scalar", "Organização das páginas"); color: Theme.secondary; font.pixelSize: Theme.caption }
        C.SelectField {
            id: arrangement
            objectName: "boardPageArrangement"
            Layout.fillWidth: true
            model: [qsTranslate("Scalar", "Uma página por vez"), qsTranslate("Scalar", "Vertical"), qsTranslate("Scalar", "Horizontal")]
            currentIndex: validIndex(App.pageArrangement)
            onActivated: index => App.pageArrangement = index
        }
        Text { text: qsTranslate("Scalar", "Tamanho da página atual");color: Theme.secondary;font.pixelSize: Theme.caption }
        C.SelectField {
            id: pagePreset;objectName: "currentPageSizeSelector"
            Layout.fillWidth: true;model: ["A4",qsTranslate("Scalar", "Carta"),qsTranslate("Scalar", "Personalizado"),qsTranslate("Scalar", "Infinito")]
            onActivated: index => { if(index!==2)root.applyPageSize(App.pageWidth>App.pageHeight) }
        }
        RowLayout {
            visible: pagePreset.currentIndex===2
            C.Field { id: pageWidth;objectName: "currentPageWidthField";Layout.fillWidth: true;placeholderText: qsTranslate("Scalar", "Largura (mm)");validator: DoubleValidator { bottom: 10;top: 5000;locale: App.localeName;decimals: 2 } onAccepted: root.applyPageSize(App.pageWidth>App.pageHeight) }
            Text { text: "×";color: Theme.secondary }
            C.Field { id: pageHeight;objectName: "currentPageHeightField";Layout.fillWidth: true;placeholderText: qsTranslate("Scalar", "Altura (mm)");validator: DoubleValidator { bottom: 10;top: 5000;locale: App.localeName;decimals: 2 } onAccepted: root.applyPageSize(App.pageWidth>App.pageHeight) }
            Text { text: "mm";color: Theme.secondary;font.pixelSize: Theme.caption }
        }
        C.ActionButton { visible: pagePreset.currentIndex===2;text: qsTranslate("Scalar", "Aplicar tamanho");iconName: "page";Layout.fillWidth: true;enabled: pageWidth.acceptableInput && pageHeight.acceptableInput && !App.documentBusy;onClicked: root.applyPageSize(App.pageWidth>App.pageHeight) }
        C.SegmentedControl {
            objectName: "currentPageOrientation"
            visible: !App.pageInfinite
            Layout.fillWidth: true;options: [qsTranslate("Scalar", "Retrato"),qsTranslate("Scalar", "Paisagem")]
            currentIndex: App.pageWidth>App.pageHeight ? 1 : 0
            onSelected: index => root.applyPageSize(index===1)
        }
        Text { Layout.fillWidth: true;wrapMode: Text.WordWrap;text: App.pageInfinite ? qsTranslate("Scalar", "Espaço ilimitado · PDF ajustado ao conteúdo") : Theme.decimal(App.pageWidth.toFixed(1))+" × "+Theme.decimal(App.pageHeight.toFixed(1))+" mm";color: Theme.secondary;font.pixelSize: Theme.caption }
        Rectangle { Layout.fillWidth: true;height: Theme.hairline;color: Theme.border;Layout.topMargin: Theme.sm;Layout.bottomMargin: Theme.sm }
        Text { text: qsTranslate("Scalar", "Grade");color: Theme.secondary;font.pixelSize: Theme.caption }
        C.SelectField {
            id: gridPreset
            objectName: "gridPresetSelector"
            Layout.fillWidth: true; model: App.gridPresets.map(p => p.builtin ? qsTranslate("Scalar", p.name) : p.name).concat([qsTranslate("Scalar", "Personalizado")])
            currentIndex: {
                const index = App.gridPresets.findIndex(p => p.gridType === root.draft.gridType && p.spacingX === root.draft.spacingX && p.spacingY === root.draft.spacingY)
                return index < 0 ? App.gridPresets.length : index
            }
            onActivated: index => root.chooseGrid(index)
        }
        Text { text: qsTranslate("Scalar", "Cor do fundo"); color: Theme.secondary; font.pixelSize: Theme.caption }
        Flow {
            Layout.fillWidth: true; Layout.preferredHeight: childrenRect.height; spacing: Theme.xs
            Repeater {
                model: Theme.backgroundColors
                C.ColorButton { required property string modelData; required property int index; objectName: "backgroundColor_" + index; swatch: modelData; selected: root.draft.color === modelData; onClicked: root.change("color",swatch.toString()) }
            }
        }
        RowLayout {
            C.Field { Layout.fillWidth: true; text: root.draft.color || "#ffffff"; onTextEdited: root.change("color",text); placeholderText: "#ffffff" }
            C.IconButton { objectName: "customBackgroundColorButton"; iconName: "palette"; label: qsTranslate("Scalar", "Cor personalizada do fundo"); onClicked: { root.colorTarget = "color"; customColor.choose(root.draft.color) } }
        }
        C.SelectField {
            id: gridType
            Layout.fillWidth: true; model: [qsTranslate("Scalar", "Sem grade"), qsTranslate("Scalar", "Pautado"), qsTranslate("Scalar", "Quadriculado"), qsTranslate("Scalar", "Pontilhado"), qsTranslate("Scalar", "Milimetrado"), qsTranslate("Scalar", "Isométrico")]
            currentIndex: validIndex(root.draft.gridType || 0); onActivated: index => root.change("gridType",index)
        }
        RowLayout {
            visible: root.draft.gridType > 0
            Text { text: qsTranslate("Scalar", "Cor da grade"); color: Theme.secondary; font.pixelSize: Theme.caption; Layout.fillWidth: true }
            Text { text: qsTranslate("Scalar", "Borda (mm)"); color: Theme.secondary; font.pixelSize: Theme.caption }
        }
        RowLayout {
            visible: root.draft.gridType > 0
            C.IconButton { iconName: "palette"; label: qsTranslate("Scalar", "Cor personalizada da grade"); onClicked: { root.colorTarget = "gridColor"; customColor.choose(root.draft.gridColor) } }
            C.Field { Layout.fillWidth: true; text: root.draft.gridColor || "#64748b"; placeholderText: qsTranslate("Scalar", "Cor da grade"); onTextEdited: root.change("gridColor",text) }
            C.Field { Layout.preferredWidth: Theme.section*2; text: Theme.decimal(root.draft.thicknessMm || 0.15); validator: DoubleValidator { bottom: 0.02; top: 2; locale: App.localeName } onTextEdited: if(acceptableInput) root.change("thicknessMm",Theme.parseDecimal(text)) }
        }
        Text { visible: root.draft.gridType > 0; text: qsTranslate("Scalar", "Espaçamento X / Y (mm)"); color: Theme.secondary; font.pixelSize: Theme.caption }
        RowLayout {
            visible: root.draft.gridType > 0
            Repeater {
                model: ["spacingX", "spacingY"]
                C.Field { required property string modelData; Layout.fillWidth: true; text: Theme.decimal(root.draft[modelData] || 5); validator: DoubleValidator { bottom: 1; top: 100; locale: App.localeName } onTextEdited: if(acceptableInput) root.change(modelData,Theme.parseDecimal(text)) }
            }
        }
        Text { visible: root.draft.gridType > 0; text: qsTranslate("Scalar", "Opacidade da grade"); color: Theme.secondary; font.pixelSize: Theme.caption }
        C.ModernSlider { visible: root.draft.gridType > 0; Layout.fillWidth: true; from: 0; to: 1; value: root.draft.opacity || 0; onMoved: root.change("opacity",value) }
        RowLayout {
            C.Field { id: presetName; Layout.fillWidth: true; placeholderText: qsTranslate("Scalar", "Nome do preset") }
            C.ActionButton { text: qsTranslate("Scalar", "Salvar"); enabled: presetName.text.trim().length > 0 && App.validBackground(root.draft); onClicked: App.saveBackgroundPreset(presetName.text,root.draft) }
        }
        Text { Layout.fillWidth: true; text: qsTranslate("Scalar", "Alterações aplicadas em tempo real"); color: Theme.secondary; font.pixelSize: Theme.caption; wrapMode: Text.WordWrap }
    }
    }
    Connections {
        target: App
        function onPageChanged() { if(root.visible)root.initialize() }
        function onChanged() { if(root.visible && JSON.stringify(root.draft)!==JSON.stringify(App.background))root.draft=Object.assign({},App.background) }
    }
}
