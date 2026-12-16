import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../components" as C
import "../theme"
C.ModernDialog {
    id: root
    objectName: "contributionDialog"
    width: Math.min(440,parent.width-Theme.xxl)
    property string copyFeedback: ""
    ContributionData { id: data }
    onOpened: copyFeedback=""
    function copyPix(payload) {
        clipboardText.text=payload ? data.pixPayload : data.pixKey
        clipboardText.selectAll()
        clipboardText.copy()
        copyFeedback=payload ? qsTranslate("Scalar", "Pix copia e cola copiado.") : qsTranslate("Scalar", "Chave Pix copiada.")
    }
    TextEdit { id: clipboardText; visible: false }
    contentItem: ColumnLayout {
        spacing: Theme.groupGap
        RowLayout {
            Layout.fillWidth: true
            Text { Layout.fillWidth: true; text: qsTranslate("Scalar", "Contribuir com o projeto"); color: Theme.text; font.pixelSize: Theme.heading; font.weight: Font.DemiBold; wrapMode: Text.WordWrap }
            C.IconButton { objectName: "closeContributionButton"; iconName: "close"; label: qsTranslate("Scalar", "Fechar"); onClicked: root.close() }
        }
        Flickable {
            id: scroll
            Layout.fillWidth: true; Layout.fillHeight: true
            Layout.minimumHeight: 0; Layout.preferredHeight: details.implicitHeight
            contentWidth: width; contentHeight: details.implicitHeight
            clip: true; boundsBehavior: Flickable.StopAtBounds
            flickableDirection: Flickable.VerticalFlick
            ColumnLayout {
                id: details
                width: scroll.width; spacing: Theme.groupGap
                Text { Layout.fillWidth: true; text: qsTranslate("Scalar", "Ajude a manter o Scalar em desenvolvimento. Sua contribuição é voluntária e pode ser de qualquer valor."); color: Theme.secondary; font.pixelSize: Theme.body; wrapMode: Text.WordWrap }
                Rectangle {
                    Layout.alignment: Qt.AlignHCenter
                    Layout.preferredWidth: Math.min(232,details.width); Layout.preferredHeight: width
                    color: "white"; radius: Theme.radiusMedium
                    Image {
                        objectName: "contributionQrCode"
                        anchors.fill: parent; anchors.margins: Theme.controlGap
                        source: "qrc:/assets/donations/pix.png"
                        fillMode: Image.PreserveAspectFit; smooth: false; mipmap: false
                        Accessible.role: Accessible.Graphic
                        Accessible.name: qsTranslate("Scalar", "QR Code Pix para contribuir com o projeto")
                    }
                }
                Text { Layout.fillWidth: true; text: qsTranslate("Scalar", "Escaneie com o aplicativo do seu banco e escolha o valor."); color: Theme.secondary; font.pixelSize: Theme.caption; wrapMode: Text.WordWrap; horizontalAlignment: Text.AlignHCenter }
                Text { Layout.fillWidth: true; text: data.receiverName; color: Theme.text; font.pixelSize: Theme.body; wrapMode: Text.WordWrap; horizontalAlignment: Text.AlignHCenter }
                Text { text: qsTranslate("Scalar", "Chave Pix aleatória"); color: Theme.secondary; font.pixelSize: Theme.caption }
                C.Field { objectName: "contributionPixKey"; Layout.fillWidth: true; text: data.pixKey; readOnly: true; font.pixelSize: Theme.caption; Accessible.name: qsTranslate("Scalar", "Chave Pix aleatória") }
            }
            ScrollBar.vertical: C.OverlayScrollBar { x: scroll.width-width; height: scroll.height }
        }
        GridLayout {
            Layout.fillWidth: true; columns: root.width<400 ? 1 : 2
            columnSpacing: Theme.controlGap; rowSpacing: Theme.controlGap
            C.ActionButton { objectName: "copyPixKeyButton"; Layout.fillWidth: true; text: qsTranslate("Scalar", "Copiar chave"); onClicked: root.copyPix(false) }
            C.ActionButton { objectName: "copyPixPayloadButton"; Layout.fillWidth: true; primary: true; text: qsTranslate("Scalar", "Copiar Pix copia e cola"); onClicked: root.copyPix(true) }
        }
        Text { Layout.fillWidth: true; text: root.copyFeedback; color: Theme.secondary; font.pixelSize: Theme.caption; Accessible.role: Accessible.StaticText; Accessible.name: text; Layout.minimumHeight: Theme.lg }
    }
}
