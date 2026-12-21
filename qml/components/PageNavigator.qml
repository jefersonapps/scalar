import QtQuick
import QtQuick.Layouts
import "../theme"
GlassPanel {
    id: root
    property alias overviewButton: counterButton
    property bool overviewOpen: false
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
        IconButton { objectName: "previousPageButton"; iconName: "back"; label: qsTranslate("Scalar", "Página anterior (")+App.commands.labels.previousPage+")"; enabled: !App.documentBusy && App.currentPage > 0; onClicked: root.previousRequested() }
        ActionButton { cornerRadius: Theme.radiusMedium; id: counterButton;objectName: "pageCounterButton"; text: (App.currentPage+1) + " / " + App.pageCount; tooltip: qsTranslate("Scalar", "Abrir páginas"); checked: root.overviewOpen; neutralChecked: true; Accessible.name: qsTranslate("Scalar", "Página atual. Abrir todas as páginas"); onClicked: root.overviewRequested() }
        IconButton { objectName: "nextPageButton"; iconName: "arrow"; label: qsTranslate("Scalar", "Próxima página (")+App.commands.labels.nextPage+")"; enabled: !App.documentBusy && App.currentPage+1 < App.pageCount; onClicked: root.nextRequested() }
        IconButton { objectName: "newPageButton"; iconName: "pageAdd"; label: qsTranslate("Scalar", "Nova página"); enabled: !App.documentBusy && App.pageCount < 1000; onClicked: root.addRequested() }
    }
}
