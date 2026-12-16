import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../components" as C
import "../theme"
Item {
    id: root
    objectName: "trashPage"
    property bool showBackButton: false
    signal backRequested()
    signal permanentDeletionRequested(var entry)
    C.PageLayout {
        objectName: "trashPageLayout"
        C.PageHeader {
            objectName: "trashPageHeader"
            title: qsTranslate("Scalar", "Lixeira")
            showBackButton: root.showBackButton
            onBackRequested: root.backRequested()
            detail: App.trashedProjects.length + (App.trashedProjects.length===1 ? " item" : qsTranslate("Scalar", " itens"))
        }
        Text { text: qsTranslate("Scalar", "Pastas e quadros excluídos ficam aqui por 30 dias. Você pode restaurá-los durante esse período."); color: Theme.secondary; font.pixelSize: Theme.body; Layout.fillWidth: true; wrapMode: Text.WordWrap }
        ListView {
            id: list
            objectName: "trashList"
            Layout.fillWidth: true; Layout.fillHeight: true
            clip: true; spacing: Theme.controlGap
            boundsBehavior: Flickable.StopAtBounds
            boundsMovement: Flickable.StopAtBounds
            flickableDirection: Flickable.VerticalFlick
            pixelAligned: true
            activeFocusOnTab: true
            model: App.trashedProjects
            delegate: Rectangle {
                required property var modelData
                width: list.width; implicitHeight: row.implicitHeight+Theme.panelPadding*2
                radius: Theme.radiusMedium; color: Theme.surface; border.color: Theme.border
                RowLayout {
                    id: row
                    anchors.fill: parent; anchors.margins: Theme.panelPadding; spacing: Theme.groupGap
                    C.Icon { name: modelData.isFolder ? "folder" : "page"; color: Theme.secondary }
                    ColumnLayout {
                        Layout.fillWidth: true; spacing: Theme.xs
                        Text { clip: true; Layout.minimumWidth: 0; text: modelData.name; color: Theme.text; font.pixelSize: Theme.body; font.weight: Font.Medium; Layout.fillWidth: true; elide: Text.ElideNone }
                        Text { text: qsTranslate("Scalar", "Expira em ") + new Date(new Date(modelData.deletedAt).getTime()+30*24*60*60*1000).toLocaleDateString(Qt.locale(App.localeName),App.localeName === "en_US" ? "MMM d, yyyy" : "dd MMM yyyy"); color: Theme.secondary; font.pixelSize: Theme.caption }
                    }
                    C.ActionButton { objectName: "restoreTrashedProject"; iconName: "undo"; text: root.width>=700 ? qsTranslate("Scalar", "Restaurar") : ""; tooltip: modelData.isFolder ? qsTranslate("Scalar", "Restaurar pasta e conteúdo") : qsTranslate("Scalar", "Restaurar quadro"); Accessible.name: tooltip; enabled: !App.busy; onClicked: App.restoreProject(modelData.id) }
                    C.ActionButton { objectName: "deleteTrashedProject"; iconName: "trash"; text: root.width>=700 ? qsTranslate("Scalar", "Excluir definitivamente") : ""; tooltip: qsTranslate("Scalar", "Excluir permanentemente"); Accessible.name: tooltip; enabled: !App.busy; onClicked: root.permanentDeletionRequested(modelData) }
                }
            }
            ScrollBar.vertical: C.OverlayScrollBar { x: list.width-width; y: 0; height: list.height }
            ColumnLayout {
                anchors.centerIn: parent
                width: Math.min(360,parent.width); spacing: Theme.groupGap
                visible: list.count===0
                C.Icon { Layout.alignment: Qt.AlignHCenter; name: "trash"; color: Theme.secondary; width: Theme.section; height: Theme.section }
                Text { Layout.fillWidth: true; text: qsTranslate("Scalar", "Sua lixeira está vazia"); color: Theme.text; font.pixelSize: Theme.lg; font.weight: Font.DemiBold; horizontalAlignment: Text.AlignHCenter }
                Text { Layout.fillWidth: true; text: qsTranslate("Scalar", "Os quadros e pastas excluídos aparecerão aqui."); color: Theme.secondary; font.pixelSize: Theme.body; wrapMode: Text.WordWrap; horizontalAlignment: Text.AlignHCenter }
            }
        }
        Text { clip: true; Layout.minimumWidth: 0; text: App.status; color: Theme.secondary; font.pixelSize: Theme.caption; Layout.fillWidth: true; elide: Text.ElideNone }
    }
}
