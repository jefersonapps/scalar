import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../components" as C
import "../theme"
C.ModernDialog {
    id: root
    objectName: "newProjectDialog"
    property color pageColor: "#ffffff"
    onOpened: { pageColor = Theme.dark ? "#000000" : "#ffffff"; nameField.text = ""; preset.currentIndex = App.defaultSize === "Carta" ? 1 : 0; orientation.currentIndex = App.defaultLandscape ? 1 : 0; background.currentIndex = background.validIndex(App.gridPresets.findIndex(p => p.name === App.defaultBackground)); nameField.forceActiveFocus() }
    contentItem: Flickable {
        implicitHeight: form.implicitHeight
        contentHeight: form.implicitHeight
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar {}
        ColumnLayout {
        id: form
        width: parent.width
        spacing: Theme.groupGap
        RowLayout {
            Layout.fillWidth: true
            ColumnLayout {
                spacing: Theme.xs
                Text { text: qsTranslate("Scalar", "Um espaço para pensar"); color: Theme.text; font.pixelSize: Theme.heading; font.weight: Font.DemiBold }
                Text { text: qsTranslate("Scalar", "Seu próximo quadro começa aqui."); color: Theme.secondary; font.pixelSize: Theme.body }
            }
            Item { Layout.fillWidth: true }
            C.IconButton { iconName: "close"; label: qsTranslate("Scalar", "Fechar"); onClicked: root.close() }
        }
        Text { text: qsTranslate("Scalar", "Nome do projeto"); color: Theme.secondary; font.pixelSize: Theme.caption }
        C.Field { id: nameField; objectName: "projectNameInput"; Layout.fillWidth: true; placeholderText: qsTranslate("Scalar", "Ex.: Aula de geometria"); maximumLength: 120 }
        Text { text: qsTranslate("Scalar", "Tamanho físico da página"); color: Theme.secondary; font.pixelSize: Theme.caption }
        C.SelectField { id: preset; Layout.fillWidth: true; objectName: "newPageSizeSelector"; model: ["A4", qsTranslate("Scalar", "Carta"), qsTranslate("Scalar", "Personalizado"), qsTranslate("Scalar", "Infinito")] }
        RowLayout {
            visible: preset.currentIndex === 2
            Layout.fillWidth: true
            spacing: Theme.controlGap
            C.Field { id: pageWidth; Layout.fillWidth: true; text: "210"; placeholderText: qsTranslate("Scalar", "Largura (mm)"); validator: DoubleValidator { bottom: 10; top: 5000; locale: App.localeName; decimals: 2 } }
            Text { text: "×"; color: Theme.secondary }
            C.Field { id: pageHeight; Layout.fillWidth: true; text: "297"; placeholderText: qsTranslate("Scalar", "Altura (mm)"); validator: DoubleValidator { bottom: 10; top: 5000; locale: App.localeName; decimals: 2 } }
            Text { text: "mm"; color: Theme.secondary; font.pixelSize: Theme.caption }
        }
        C.SegmentedControl { id: orientation; visible: preset.currentIndex !== 3; Layout.fillWidth: true; options: [qsTranslate("Scalar", "Retrato"), qsTranslate("Scalar", "Paisagem")]; onSelected: index => currentIndex = index }
        Text { text: qsTranslate("Scalar", "Grade da página"); color: Theme.secondary; font.pixelSize: Theme.caption }
        C.SelectField { id: background; Layout.fillWidth: true; model: App.gridPresets.map(p => p.builtin ? qsTranslate("Scalar", p.name) : p.name) }
        Text { text: qsTranslate("Scalar", "Cor do fundo · padrão acompanha o tema"); color: Theme.secondary; font.pixelSize: Theme.caption }
        C.ColorPicker { Layout.fillWidth: true; colors: Theme.backgroundColors; selectedColor: root.pageColor; onPicked: value => root.pageColor = value }
        Text {
            Layout.fillWidth: true
            text: preset.currentIndex === 0 ? "A4 · 210 × 297 mm" : preset.currentIndex === 1 ? qsTranslate("Scalar", "Carta · 215,9 × 279,4 mm") : preset.currentIndex === 3 ? qsTranslate("Scalar", "Desenhe sem limites · o PDF inclui todo o conteúdo com margem") : qsTranslate("Scalar", "Dimensões em milímetros · mínimo 10, máximo 5000")
            color: Theme.secondary; font.pixelSize: Theme.caption; wrapMode: Text.WordWrap
        }
        C.ActionButton {
            objectName: "createProjectButton"; text: qsTranslate("Scalar", "Criar quadro"); primary: true; Layout.fillWidth: true
            enabled: !App.busy && background.currentIndex >= 0 && background.currentIndex < background.count && (preset.currentIndex !== 2 || (pageWidth.acceptableInput && pageHeight.acceptableInput))
            onClicked: { App.newProject(nameField.text, ["A4","Carta","Personalizado","Infinito"][preset.currentIndex], Theme.parseDecimal(pageWidth.text), Theme.parseDecimal(pageHeight.text), orientation.currentIndex === 1, App.gridPresets[background.currentIndex].name,root.pageColor.toString()); if (App.active) root.close() }
        }
    }
    }
}
