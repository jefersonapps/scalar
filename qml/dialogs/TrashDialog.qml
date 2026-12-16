import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../components" as C
import "../theme"
C.ModernDialog {
    id: root
    objectName: "trashDialog"
    signal permanentDeletionRequested(var entry)
    contentItem: ColumnLayout {
        spacing: Theme.controlGap
        RowLayout {
            Text { text: qsTranslate("Scalar", "Lixeira"); color: Theme.text; font.pixelSize: Theme.heading; font.weight: Font.DemiBold; Layout.fillWidth: true }
            C.IconButton { iconName: "close"; label: qsTranslate("Scalar", "Fechar lixeira"); onClicked: root.close() }
        }
        Text { text: qsTranslate("Scalar", "Pastas e quadros excluídos ficam aqui por 30 dias."); color: Theme.secondary; font.pixelSize: Theme.caption; Layout.fillWidth: true; wrapMode: Text.WordWrap }
        ListView {
            id: list
            Layout.fillWidth: true; Layout.preferredHeight: Math.min(Theme.section*6,Math.max(Theme.section*2,contentHeight)); clip: true; spacing: Theme.controlGap
            model: App.trashedProjects
            delegate: C.GlassPanel {
                required property var modelData
                width: list.width; implicitHeight: row.implicitHeight+Theme.md*2; radius: Theme.radiusMedium
                RowLayout {
                    id: row; anchors.fill: parent; anchors.margins: Theme.md; spacing: Theme.controlGap
                    C.Icon { name: modelData.isFolder ? "folder" : "page"; color: Theme.secondary; Layout.preferredWidth: Theme.icon; Layout.preferredHeight: Theme.icon }
                    ColumnLayout {
                        Layout.fillWidth: true; spacing: Theme.xs
                        Text { clip: true; Layout.minimumWidth: 0; text: modelData.name; color: Theme.text; font.pixelSize: Theme.body; font.weight: Font.Medium; Layout.fillWidth: true; elide: Text.ElideNone }
                        Text { text: qsTranslate("Scalar", "Expira em ") + new Date(new Date(modelData.deletedAt).getTime()+30*24*60*60*1000).toLocaleDateString(Qt.locale(App.localeName),App.localeName === "en_US" ? "MMM d, yyyy" : "dd MMM yyyy"); color: Theme.secondary; font.pixelSize: Theme.caption }
                    }
                    C.IconButton { objectName: "restoreTrashedProject"; iconName: "undo"; label: modelData.isFolder ? qsTranslate("Scalar", "Restaurar pasta e conteúdo") : qsTranslate("Scalar", "Restaurar quadro"); enabled: !App.busy; onClicked: App.restoreProject(modelData.id) }
                    C.IconButton { objectName: "deleteTrashedProject"; iconName: "trash"; label: qsTranslate("Scalar", "Excluir permanentemente"); enabled: !App.busy; onClicked: root.permanentDeletionRequested(modelData) }
                }
            }
            ScrollBar.vertical: ScrollBar {}
            Text { anchors.centerIn: parent; visible: list.count === 0; text: qsTranslate("Scalar", "Sua lixeira está vazia."); color: Theme.secondary; font.pixelSize: Theme.body }
        }
        Text { text: App.status; color: Theme.secondary; font.pixelSize: Theme.caption; Layout.fillWidth: true; wrapMode: Text.WordWrap }
    }
}
