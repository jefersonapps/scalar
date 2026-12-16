import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../components" as C
import "../theme"
C.ModernDialog {
    id: root
    objectName: "importPdfDialog"
    closePolicy: App.pdfBusy ? Popup.NoAutoClose : Popup.CloseOnEscape
    onOpened: { mode.currentIndex = 0; range.text = "" }
    onClosed: App.cancelPdfImport()
    Connections {
        target: App
        function onPdfImportRequested() { root.open() }
        function onPdfImported() { root.close() }
    }
    contentItem: ColumnLayout {
        spacing: Theme.controlGap
        Text { text: qsTranslate("Scalar", "Importar PDF"); color: Theme.text; font.pixelSize: Theme.heading; font.weight: Font.DemiBold }
        Text { clip: true; Layout.minimumWidth: 0; text: App.pdfBusy ? qsTranslate("Scalar", "Lendo documento") : App.pdfName + " · " + App.pdfPageCount + qsTranslate("Scalar", " páginas"); Layout.fillWidth: true; elide: Text.ElideNone; color: Theme.secondary; font.pixelSize: Theme.body }
        C.SegmentedControl { id: mode; Layout.fillWidth: true; options: [qsTranslate("Scalar", "Todas as páginas"),qsTranslate("Scalar", "Páginas específicas")]; enabled: !App.pdfBusy; onSelected: index => currentIndex = index }
        C.Field { id: range; objectName: "pdfPageRange"; Layout.fillWidth: true; visible: mode.currentIndex === 1; placeholderText: qsTranslate("Scalar", "Ex.: 1, 3-5") }
        Text { text: qsTranslate("Scalar", "Cada página do PDF vira uma página do quadro, preservando suas medidas. As anotações ficam acima do documento."); Layout.fillWidth: true; wrapMode: Text.WordWrap; color: Theme.secondary; font.pixelSize: Theme.caption }
        Text { text: App.pdfError; visible: text.length > 0; Layout.fillWidth: true; wrapMode: Text.WordWrap; color: Theme.danger; font.pixelSize: Theme.body }
        RowLayout {
            C.ActionButton { text: qsTranslate("Scalar", "Cancelar"); Layout.fillWidth: true; enabled: !App.pdfBusy; onClicked: root.close() }
            C.ActionButton { objectName: "confirmPdfImport"; text: qsTranslate("Scalar", "Importar"); primary: true; Layout.fillWidth: true; enabled: !App.pdfBusy && App.pdfPageCount > 0 && (mode.currentIndex === 0 || range.text.trim().length > 0); onClicked: App.importPdfPages(mode.currentIndex === 0 ? "" : range.text) }
        }
    }
}
