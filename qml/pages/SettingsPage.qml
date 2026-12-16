import QtQuick
import QtQuick.Layouts
import "../components" as C
import "../theme"
Item {
    id: root
    objectName: "settingsPage"
    property bool showBackButton: false
    signal backRequested()
    C.PageLayout {
        objectName: "settingsPageLayout"
        C.PageHeader {
            objectName: "settingsPageHeader"
            title: qsTranslate("Scalar", "Configurações")
            showBackButton: root.showBackButton
            onBackRequested: root.backRequested()
        }
        Text { text: qsTranslate("Scalar", "Preferências salvas neste dispositivo para todos os quadros."); Layout.fillWidth: true; wrapMode: Text.WordWrap; color: Theme.secondary; font.pixelSize: Theme.body }
        C.SettingsContent {
            Layout.fillWidth: true
            Layout.fillHeight: true
            showHeading: false
        }
    }
}
