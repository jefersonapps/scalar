import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../components" as C
import "../theme"
C.ModernDialog {
    id: root
    objectName: "importPdfDialog"
    property bool preparing: false
    property bool importQueued: false
    property string firstPageId: ""
    readonly property bool busy: App.pdfBusy || preparing
    closePolicy: busy ? Popup.NoAutoClose : Popup.CloseOnEscape
    enter: Transition {}
    function confirmImport() {
        if (busy) return
        preparing = true
        importQueued = true
    }
    function importAfterFrame() {
        if (!preparing || !visible) return
        App.importPdfPages(mode.currentIndex === 0 ? "" : range.text, arrangement.currentIndex + 1)
        if (!firstPageId) preparing = false
    }
    function finishWhenReady() {
        if (!firstPageId || App.readingPreviews[firstPageId] === undefined) return
        firstPageId = ""
        root.close()
    }
    Connections {
        target: root.parent.Window.window
        enabled: root.importQueued
        function onFrameSwapped() {
            if (!root.importQueued) return
            root.importQueued = false
            Qt.callLater(root.importAfterFrame)
        }
    }
    onAboutToShow: { mode.currentIndex = 0; range.text = ""; arrangement.currentIndex = 0 }
    onClosed: {
        preparing = false
        importQueued = false
        firstPageId = ""
        App.cancelPdfImport()
    }
    Connections {
        target: App
        function onPdfImportRequested() { root.open() }
        function onPdfImported() {
            if (!root.preparing || !App.pageArrangement) {
                root.close()
                return
            }
            root.firstPageId = App.pages[App.currentPage].id
            root.finishWhenReady()
        }
        function onReadingPreviewsChanged() { root.finishWhenReady() }
    }
    contentItem: ColumnLayout {
        spacing: Theme.controlGap
        Text { text: qsTranslate("Scalar", "Importar PDF"); color: Theme.text; font.pixelSize: Theme.heading; font.weight: Font.DemiBold }
        Text { clip: true; Layout.minimumWidth: 0; text: root.preparing ? qsTranslate("Scalar", "Preparando a primeira página…") : App.pdfBusy ? qsTranslate("Scalar", "Lendo documento") : App.pdfName + " · " + App.pdfPageCount + qsTranslate("Scalar", " páginas"); Layout.fillWidth: true; elide: Text.ElideNone; color: Theme.secondary; font.pixelSize: Theme.body }
        ProgressBar { objectName: "pdfImportProgress"; Layout.fillWidth: true; visible: root.busy; indeterminate: visible }
        ColumnLayout {
            Layout.fillWidth: true
            visible: !root.busy
            spacing: Theme.controlGap
            C.SegmentedControl { id: mode; Layout.fillWidth: true; options: [qsTranslate("Scalar", "Todas as páginas"),qsTranslate("Scalar", "Páginas específicas")]; enabled: !App.pdfBusy; onSelected: index => currentIndex = index }
            C.Field { id: range; objectName: "pdfPageRange"; Layout.fillWidth: true; visible: mode.currentIndex === 1; placeholderText: qsTranslate("Scalar", "Ex.: 1, 3-5") }
            Text { text: qsTranslate("Scalar", "Organização das páginas"); color: Theme.secondary; font.pixelSize: Theme.caption }
            C.SegmentedControl {
                id: arrangement
                objectName: "pdfPageArrangement"
                Layout.fillWidth: true
                options: [qsTranslate("Scalar", "Vertical"), qsTranslate("Scalar", "Horizontal")]
                enabled: !App.pdfBusy
                onSelected: index => currentIndex = index
            }
            Text { text: qsTranslate("Scalar", "Cada página do PDF vira uma página do quadro, preservando suas medidas. As anotações ficam acima do documento."); Layout.fillWidth: true; wrapMode: Text.WordWrap; color: Theme.secondary; font.pixelSize: Theme.caption }
            Text { text: App.pdfError; visible: text.length > 0; Layout.fillWidth: true; wrapMode: Text.WordWrap; color: Theme.danger; font.pixelSize: Theme.body }
            RowLayout {
                C.ActionButton { text: qsTranslate("Scalar", "Cancelar"); Layout.fillWidth: true; enabled: !App.pdfBusy; onClicked: root.close() }
                C.ActionButton { objectName: "confirmPdfImport"; text: qsTranslate("Scalar", "Importar"); primary: true; Layout.fillWidth: true; enabled: !root.busy && App.pdfPageCount > 0 && (mode.currentIndex === 0 || range.text.trim().length > 0); onClicked: root.confirmImport() }
            }
        }
    }
}
