import QtQuick
import QtQuick.Layouts
import "../theme"
GlassPanel {
    id: root
    property alias overviewButton: counterButton
    property bool overviewOpen: false
    property bool arrangementAvailable: false
    property bool arrangementOpen: false
    property int displayedPage: App.currentPage
    signal arrangementRequested()
    signal previousRequested()
    signal nextRequested()
    signal addRequested()
    signal overviewRequested()
    implicitWidth: controls.implicitWidth + Theme.xs * 2
    implicitHeight: Theme.touch + Theme.xs * 2
    radius: Theme.radiusMedium + Theme.xs
    RowLayout {
        id: controls
        anchors.centerIn: parent
        spacing: Theme.xs
        IconButton {
            objectName: "arrangedPagesButton"
            visible: root.arrangementAvailable
            iconName: "pages"
            label: qsTranslate("Scalar", "Visualizar páginas em sequência")
            checked: root.arrangementOpen
            onClicked: root.arrangementRequested()
        }
        IconButton { objectName: "previousPageButton"; iconName: "back"; label: qsTranslate("Scalar", "Página anterior (")+App.commands.labels.previousPage+")"; enabled: !App.documentBusy && root.displayedPage > 0; onClicked: root.previousRequested() }
        ActionButton { cornerRadius: Theme.radiusMedium; id: counterButton;objectName: "pageCounterButton"; text: (root.displayedPage+1) + " / " + App.pageCount; tooltip: qsTranslate("Scalar", "Abrir páginas"); checked: root.overviewOpen; neutralChecked: true; Accessible.name: qsTranslate("Scalar", "Página atual. Abrir todas as páginas"); onClicked: root.overviewRequested() }
        IconButton { objectName: "nextPageButton"; iconName: "arrow"; label: qsTranslate("Scalar", "Próxima página (")+App.commands.labels.nextPage+")"; enabled: !App.documentBusy && root.displayedPage+1 < App.pageCount; onClicked: root.nextRequested() }
        IconButton { objectName: "newPageButton"; iconName: "pageAdd"; label: qsTranslate("Scalar", "Nova página"); enabled: !App.documentBusy && App.pageCount < 1000; onClicked: root.addRequested() }
    }
}
