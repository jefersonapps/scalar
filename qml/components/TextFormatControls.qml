import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../theme"
RowLayout {
    id: root
    property var editor
    readonly property bool popupOpen: fonts.expanded || fontSize.popup.visible || lineSpacing.popup.visible || customColor.visible
    property var canvas
    readonly property string selectedId: canvas.selectedCount===1 && canvas.selectionName==="Texto" ? canvas.selectedTextId() : ""
    readonly property var values: {
        if(editor.active)return Object.assign({},editor.draft,{
            alignment:editor.currentAlignment,
            fontSizePt:editor.selectionStyle.fontSizePt || editor.draft.fontSizePt,
            lineSpacing:editor.selectionStyle.lineSpacing || editor.draft.lineSpacing
        })
        const values=selectedId ? App.textValues(selectedId) : editor.defaults
        if(selectedId && values.paragraphs && values.paragraphs.length && values.paragraphs[0].start===0)
            return Object.assign({},values,{alignment:values.paragraphs[0].alignment})
        return values
    }
    readonly property var emphasis: editor.active ? editor.selectionStyle : values
    function apply(action) {
        if(!editor.active && selectedId){editor.begin(Qt.rect(0,0,60,18),selectedId);Qt.callLater(action)}
        else action()
    }
    function change(key,value) {
        apply(function(){
            if(editor.active){editor.change(key,value);editor.focusText()}
            else {const next=Object.assign({},editor.defaults);next[key]=value;editor.defaults=next;if(key==="latexEnabled")App.sessionLatexEnabled=value}
        })
    }
    function color(value) {
        apply(function(){if(editor.active)editor.applyColor(value);else change("color",value.toString())})
    }
    objectName: "inlineTextControls"
    enabled: !editor.committing
    spacing: Theme.xs
    FontSelector {
        id: fonts
        objectName: "toolbarTextFont"
        implicitWidth: 148; implicitHeight: 32; Layout.maximumHeight: 32
        fontFamily: root.values.fontFamily || App.defaultTextFont
        onPicked: family => root.change("fontFamily",family)
    }
    function includeCurrent(options, value) {
        return options.includes(value) ? options : options.concat([value]).sort((a,b) => a-b)
    }
    SelectField {
        id: fontSize
        objectName: "toolbarTextSize"
        implicitWidth: 82; implicitHeight: 32; Layout.maximumHeight: 32
        editable: true
        model: root.includeCurrent([6,8,9,10,11,12,14,16,18,20,22,24,26,28,32,36,48,72,96,144], Number(root.values.fontSizePt || 16))
        currentIndex: model.indexOf(Number(root.values.fontSizePt || 16))
        Binding { target: fontSize; property: "editText"; value: String(root.values.fontSizePt || 16); when: !sizeInput.activeFocus; restoreMode: Binding.RestoreNone }
        Accessible.name: qsTranslate("Scalar", "Tamanho da fonte em pontos")
        validator: DoubleValidator { bottom: 6; top: 144; locale: App.localeName }
        contentItem: TextInput {
            id: sizeInput
            text: fontSize.editText; color: Theme.text; font.pixelSize: Theme.body
            verticalAlignment: TextInput.AlignVCenter
            selectByMouse: true; validator: fontSize.validator
            onTextEdited: fontSize.editText=text
            onEditingFinished: if(acceptableInput && Theme.parseDecimal(text)!==root.values.fontSizePt)root.change("fontSizePt",Theme.parseDecimal(text))
            NumericScrubber { input: sizeInput; minimum: 6; maximum: 144; step: 1; onEdited: {fontSize.editText=sizeInput.text;root.change("fontSizePt",Theme.parseDecimal(sizeInput.text))} }
        }
        onActivated: index => root.change("fontSizePt",model[index])
        onAccepted: if(acceptableInput)root.change("fontSizePt",Theme.parseDecimal(editText))
    }
    Repeater {
        model: ["B","I"]
        IconButton {
            required property string modelData
            objectName: modelData==="B" ? "inlineBoldButton" : "inlineItalicButton"
            implicitWidth: 32; implicitHeight: 32; Layout.maximumHeight: 32
            iconName: modelData==="B" ? "bold" : "italic"
            label: modelData==="B" ? qsTranslate("Scalar", "Negrito (")+App.commands.labels.textBold+")" : qsTranslate("Scalar", "Itálico (")+App.commands.labels.textItalic+")"
            focusPolicy: Qt.NoFocus
            selected: (modelData==="B" ? root.emphasis.bold : root.emphasis.italic) || false
            Accessible.checkable: true
            Accessible.checked: selected
            onClicked: root.apply(function(){if(root.editor.active)root.editor.toggleEmphasis(modelData==="B");else root.change(modelData==="B" ? "bold" : "italic",!selected)})
        }
    }
    ActionButton {
        objectName: "inlineLatexButton"
        implicitWidth: 58; implicitHeight: 32; Layout.maximumHeight: 32
        text: "LaTeX"; focusPolicy: Qt.NoFocus
        checked: root.editor.active || root.selectedId ? root.values.latexEnabled!==false : App.sessionLatexEnabled
        onClicked: root.change("latexEnabled",!checked)
    }
    TextAlignmentControls {
        objectName: "toolbarTextAlignment"
        Layout.maximumHeight: 32
        alignment: root.values.alignment || 0
        Accessible.name: qsTranslate("Scalar", "Alinhamento do texto")
        onPicked: value => root.change("alignment",value)
    }
    SelectField {
        id: lineSpacing
        objectName: "toolbarTextLineSpacing"
        implicitWidth: 82; implicitHeight: 32; Layout.maximumHeight: 32
        editable: true
        model: factors.map(value => Theme.decimal(value))
        readonly property var factors: root.includeCurrent([1,1.15,1.5,2,2.5,3], Number(root.values.lineSpacing || 1))
        currentIndex: factors.indexOf(Number(root.values.lineSpacing || 1))
        validator: RegularExpressionValidator { regularExpression: /^(?:0[.,][5-9][0-9]*|[12](?:[.,][0-9]*)?|3(?:[.,]0*)?)$/ }
        function commit(value) {
            const factor=Number(String(value).replace(",","."))
            if(isFinite(factor) && factor>=.5 && factor<=3)root.change("lineSpacing",factor)
            else editText=Theme.decimal(root.values.lineSpacing || 1)
        }
        Binding { target: lineSpacing; property: "editText"; value: Theme.decimal(root.values.lineSpacing || 1); when: !spacingInput.activeFocus; restoreMode: Binding.RestoreNone }
        contentItem: TextInput {
            id: spacingInput
            objectName: "toolbarTextLineSpacingInput"
            text: lineSpacing.editText; color: Theme.text; font.pixelSize: Theme.body
            verticalAlignment: TextInput.AlignVCenter
            selectByMouse: true; validator: lineSpacing.validator
            onTextEdited: lineSpacing.editText=text
            onEditingFinished: if(Number(text.replace(",","."))!==root.values.lineSpacing)lineSpacing.commit(text)
            NumericScrubber { input: spacingInput; minimum: .5; maximum: 3; step: .05; onEdited: {lineSpacing.editText=spacingInput.text;lineSpacing.commit(spacingInput.text)} }
        }
        Accessible.name: qsTranslate("Scalar", "Espaçamento entre linhas")
        ToolTip.visible: hovered
        ToolTip.text: qsTranslate("Scalar", "Espaçamento entre linhas: escolha na lista ou digite um valor de 0,5 a 3.")
        ToolTip.delay: Theme.tooltipDelay
        onActivated: index => root.change("lineSpacing",factors[index])
        onAccepted: lineSpacing.commit(editText)
    }
    Repeater {
        model: [App.pageColor.hslLightness<0.5 ? Theme.inkNeutralOnDark : Theme.inkNeutralOnLight].concat(Theme.inkHues.map((h,i)=>Qt.hsla(h,Theme.inkSaturations[i],App.pageColor.hslLightness<0.5 ? Theme.inkLightnessOnDark[i] : Theme.inkLightnessOnLight[i],1)))
        ColorButton {
            required property var modelData
            required property int index
            objectName: "inlineTextColor_"+index
            implicitWidth: 30; implicitHeight: 32; Layout.maximumHeight: 32
            swatch: modelData; selected: Qt.colorEqual(root.emphasis.color || root.values.color || root.canvas.penColor,swatch)
            focusPolicy: Qt.NoFocus
            onClicked: root.color(swatch)
        }
    }
    IconButton {
        objectName: "toolbarTextCustomColor"
        implicitWidth: 32; implicitHeight: 32; Layout.maximumHeight: 32
        iconName: "plus"; label: qsTranslate("Scalar", "Cor personalizada do texto"); focusPolicy: Qt.NoFocus
        onClicked: customColor.choose(root.emphasis.color || root.values.color || root.canvas.penColor)
    }
    CustomColorDialog {
        id: customColor
        parent: root.Overlay.overlay
        onChosen: value => root.color(value)
        onClosed: if(root.editor.active)root.editor.focusText()
    }
}
