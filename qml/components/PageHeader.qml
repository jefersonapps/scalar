import QtQuick
import QtQuick.Layouts
import "../theme"
RowLayout {
    id: root
    property alias title: heading.text
    property bool showBackButton: false
    signal backRequested()
    property string detail: ""
    Layout.fillWidth: true
    Layout.minimumHeight: Theme.touch
    Layout.preferredHeight: Theme.touch
    spacing: Theme.groupGap
    IconButton { visible: root.showBackButton; iconName: "back"; label: qsTranslate("Scalar", "Voltar aos quadros"); onClicked: root.backRequested() }
    Text { id: heading; Layout.fillWidth: true; text: ""; color: Theme.text; font.pixelSize: Theme.heading; font.weight: Font.DemiBold }
    Text { visible: root.detail.length>0; text: root.detail; color: Theme.secondary; font.pixelSize: Theme.caption }
}
