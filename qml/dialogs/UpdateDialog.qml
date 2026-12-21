import QtQuick
import QtQuick.Layouts
import "../components" as C
import "../theme"

C.ModernDialog {
    id: root
    objectName: "updateDialog"
    required property var updates
    property bool launchFailed: false
    readonly property url downloadUrl: updates.storeInstallation
        ? "ms-windows-store://downloadsandupdates"
        : "https://appscalar.vercel.app/#download"

    onOpened: {
        launchFailed = false
        if (!updates.storeInstallation)
            updates.check()
    }

    contentItem: ColumnLayout {
        spacing: Theme.groupGap
        RowLayout {
            Layout.fillWidth: true
            Text {
                Layout.fillWidth: true
                text: qsTranslate("Scalar", "Versão e atualizações")
                color: Theme.text
                font.pixelSize: Theme.heading
                font.weight: Font.DemiBold
            }
            C.IconButton {
                iconName: "close"
                label: qsTranslate("Scalar", "Fechar")
                onClicked: root.close()
            }
        }
        Text {
            objectName: "installedVersionLabel"
            text: qsTranslate("Scalar", "Versão instalada: %1").arg(Qt.application.version)
            color: Theme.text
            font.pixelSize: Theme.body
        }
        Text {
            objectName: "updateStatusLabel"
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            color: Theme.secondary
            font.pixelSize: Theme.body
            text: {
                if (root.launchFailed)
                    return qsTranslate("Scalar", "Não foi possível abrir o destino da atualização.")
                if (root.updates.storeInstallation)
                    return qsTranslate("Scalar", "Verifique e instale atualizações na Microsoft Store.")
                if (root.updates.checking || !root.opened)
                    return qsTranslate("Scalar", "Verificando atualizações…")
                if (root.updates.checkFailed)
                    return qsTranslate("Scalar", "Não foi possível verificar se há atualizações.")
                if (root.updates.availableVersion)
                    return qsTranslate("Scalar", "Versão %1 disponível.").arg(root.updates.availableVersion)
                return qsTranslate("Scalar", "O Scalar está atualizado.")
            }
        }
        RowLayout {
            Layout.fillWidth: true
            Item { Layout.fillWidth: true }
            C.ActionButton {
                visible: !root.updates.storeInstallation && root.updates.checkFailed
                text: qsTranslate("Scalar", "Tentar novamente")
                onClicked: {
                    root.launchFailed = false
                    root.updates.check()
                }
            }
            C.ActionButton {
                objectName: "openUpdateDestinationButton"
                primary: true
                text: root.updates.storeInstallation ? qsTranslate("Scalar", "Atualizar na Microsoft Store")
                    : root.updates.availableVersion ? qsTranslate("Scalar", "Baixar atualização")
                    : qsTranslate("Scalar", "Abrir página de downloads")
                onClicked: root.launchFailed = !Qt.openUrlExternally(root.downloadUrl)
            }
        }
    }
}
