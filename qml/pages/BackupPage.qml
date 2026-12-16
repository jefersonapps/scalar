import QtQuick
import QtQuick.Layouts
import QtQuick.Dialogs
import "../components" as C
import "../theme"

Item {
    id: root
    objectName: "backupPage"
    property bool showBackButton: false
    signal backRequested()
    property bool resetRequested: false
    property url source
    property string feedback: ""
    function report(error, success) { feedback=error || success }
    component Instruction: Text {
        Layout.fillWidth: true
        Layout.maximumWidth: 720
        wrapMode: Text.WordWrap
        color: Theme.secondary
        font.pixelSize: Theme.body
    }
    C.PageLayout {
        C.PageHeader { title: "Backup"; showBackButton: root.showBackButton; onBackRequested: root.backRequested() }
        Instruction { text: qsTranslate("Scalar", "Salve seus quadros, pastas, lixeira, atalhos e preferências em um único arquivo ZIP. Escolha onde guardar a cópia para poder recuperá-la mais tarde.") }
        C.ActionButton { text: qsTranslate("Scalar", "Criar backup"); iconName: "save"; primary: true; enabled: !App.busy && !App.exporting; onClicked: {
            save.selectedFile=App.suggestedSaveFile(save.currentFolder,"backup_scalar_"+Qt.formatDate(new Date(),"dd-MM-yyyy"),"zip")
            save.open()
        } }
        Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Theme.border; Layout.topMargin: Theme.lg; Layout.bottomMargin: Theme.sm }
        Instruction { text: qsTranslate("Scalar", "Para levar sua biblioteca a outro computador, copie o ZIP para ele, abra o Scalar e selecione o arquivo abaixo. Ao confirmar, os dados do backup substituirão a biblioteca e as configurações atuais.") }
        C.ActionButton { text: qsTranslate("Scalar", "Importar backup"); iconName: "import"; enabled: !App.busy && !App.exporting; onClicked: openFile.open() }
        Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Theme.border; Layout.topMargin: Theme.lg; Layout.bottomMargin: Theme.sm }
        Instruction { text: qsTranslate("Scalar", "Para começar com uma biblioteca vazia, restaure os padrões de fábrica. Isso apaga os quadros, as pastas, a lixeira e as preferências deste dispositivo após sua confirmação. Crie um backup antes se quiser recuperar esses dados.") }
        C.ActionButton { objectName: "factoryResetButton"; text: qsTranslate("Scalar", "Restaurar padrões de fábrica"); iconName: "trash"; enabled: !App.busy && !App.exporting; onClicked: { root.resetRequested=true;confirm.open() } }
        Text { Layout.fillWidth: true; wrapMode: Text.WordWrap; color: Theme.text; text: root.feedback }
        Item { Layout.fillHeight: true }
    }
    FileDialog {
        id: save
        title: qsTranslate("Scalar", "Salvar backup do Scalar"); nameFilters: [qsTranslate("Scalar", "Backup do Scalar (*.zip)")]
        fileMode: FileDialog.SaveFile; defaultSuffix: "zip"
        onAccepted: root.report(App.exportBackup(selectedFile),qsTranslate("Scalar", "Backup salvo."))
    }
    FileDialog {
        id: openFile
        title: qsTranslate("Scalar", "Importar backup do Scalar"); nameFilters: [qsTranslate("Scalar", "Backup do Scalar (*.zip)")]
        onAccepted: {root.source=selectedFile;root.resetRequested=false;confirm.open()}
    }
    C.ModernDialog {
        id: confirm
        objectName: "backupConfirmation"
        contentItem: ColumnLayout {
            spacing: Theme.groupGap
            Text { Layout.fillWidth: true; wrapMode: Text.WordWrap; color: Theme.text; font.pixelSize: Theme.heading; text: root.resetRequested ? qsTranslate("Scalar", "Apagar todos os dados do Scalar?") : qsTranslate("Scalar", "Substituir os dados deste dispositivo?") }
            Text { Layout.fillWidth: true; wrapMode: Text.WordWrap; color: Theme.secondary; text: root.resetRequested ? qsTranslate("Scalar", "Todos os quadros da biblioteca, pastas, itens da lixeira e configurações serão perdidos. Esta ação não pode ser desfeita. Sem um backup anterior, não será possível recuperar esses dados.") : qsTranslate("Scalar", "Os quadros e as configurações atuais serão substituídos pelos dados do backup selecionado.") }
            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.controlGap
                C.ActionButton {
                    objectName: "cancelBackupConfirmation"
                    text: qsTranslate("Scalar", "Cancelar")
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    onClicked: confirm.close()
                }
                C.ActionButton {
                    objectName: "acceptBackupConfirmation"
                    destructive: root.resetRequested
                    iconName: root.resetRequested ? "trash" : "import"
                    centerIconWithText: true
                    text: root.resetRequested ? qsTranslate("Scalar", "Apagar tudo") : qsTranslate("Scalar", "Importar")
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    onClicked: {
                        confirm.close()
                        if(root.resetRequested)root.report(App.factoryReset(),qsTranslate("Scalar", "Padrões de fábrica restaurados."))
                        else root.report(App.importBackup(root.source),qsTranslate("Scalar", "Backup restaurado."))
                    }
                }
            }
        }
    }
}
