import QtQuick
import QtQuick.Layouts
import "../components" as C
import "../theme"
C.ModernDialog {
    id: root
    objectName: "deleteProjectDialog"
    property var entry: ({})
    property bool permanent: false
    property bool missing: false
    function ask(project, forever) {
        entry = project
        permanent = forever
        missing = !forever && App.projectFileMissing(project.id)
        open()
    }
    contentItem: ColumnLayout {
        spacing: Theme.groupGap
        Text { text: root.missing ? qsTranslate("Scalar", "Remover da biblioteca?") : root.permanent ? qsTranslate("Scalar", "Excluir permanentemente?") : qsTranslate("Scalar", "Mover para a lixeira?"); color: Theme.text; font.pixelSize: Theme.heading; font.weight: Font.DemiBold; Layout.fillWidth: true; wrapMode: Text.WordWrap }
        Text { clip: true; Layout.minimumWidth: 0; text: root.entry.name || ""; color: Theme.text; font.pixelSize: Theme.body; font.weight: Font.DemiBold; Layout.fillWidth: true; elide: Text.ElideNone }
        Text {
            text: root.missing ? qsTranslate("Scalar", "O arquivo original não foi encontrado. Apenas o registro do quadro será removido da biblioteca.")
                : root.permanent ? (root.entry.isFolder ? qsTranslate("Scalar", "A pasta, seus quadros e suas subpastas serão removidos deste dispositivo. Esta ação não pode ser desfeita.") : qsTranslate("Scalar", "O quadro e suas imagens serão removidos deste dispositivo. Esta ação não pode ser desfeita."))
                : qsTranslate("Scalar", "Você poderá restaurar este quadro durante 30 dias. Após esse prazo, ele será excluído automaticamente.")
            color: Theme.secondary; font.pixelSize: Theme.body; Layout.fillWidth: true; wrapMode: Text.WordWrap
        }
        RowLayout {
            C.ActionButton { objectName: "cancelProjectDeletion"; text: qsTranslate("Scalar", "Cancelar"); Layout.fillWidth: true; onClicked: root.close() }
            C.ActionButton {
                objectName: "confirmProjectDeletion"
                text: root.missing ? qsTranslate("Scalar", "Remover da biblioteca") : root.permanent ? qsTranslate("Scalar", "Excluir definitivamente") : qsTranslate("Scalar", "Mover para lixeira")
                primary: true; Layout.fillWidth: true; enabled: !App.busy
                onClicked: {
                    if (root.permanent) App.deleteProjectPermanently(root.entry.id)
                    else App.trashProject(root.entry.id, root.missing)
                    root.close()
                }
            }
        }
    }
}
