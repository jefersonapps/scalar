import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../theme"
AbstractButton {
    id: root
    objectName: "folderCard_" + folderId
    property string folderId: ""
    readonly property string importFolderId: folderId
    property bool importDropActive: false
    readonly property bool dropHighlighted: drop.containsDrag || importDropActive
    property string folderName: ""
    property color folderColor: Theme.accent
    property int projectCount: 0
    signal editRequested()
    signal contextRequested(real x, real y)
    implicitWidth: Theme.folderCardWidth; implicitHeight: Theme.folderCardHeight
    hoverEnabled: true; padding: Theme.md
    Accessible.name: qsTranslate("Scalar", "Abrir pasta ") + folderName
    background: Rectangle {
        radius: Theme.radiusMedium
        color: Qt.rgba(root.folderColor.r,root.folderColor.g,root.folderColor.b,root.dropHighlighted ? .3 : root.hovered ? .16 : .08)
        border.color: root.dropHighlighted ? root.folderColor : Theme.border
        border.width: root.dropHighlighted ? Theme.focusBorder : Theme.hairline
    }
    contentItem: RowLayout {
        spacing: Theme.sm
        Icon { name: "folder"; color: root.folderColor }
        ColumnLayout {
            Layout.fillWidth: true; spacing: Theme.xs
            Text { clip: true; Layout.minimumWidth: 0; Layout.fillWidth: true; text: root.folderName; elide: Text.ElideNone; color: Theme.text; font.pixelSize: Theme.body; font.weight: Font.DemiBold }
            Text { text: root.projectCount + (root.projectCount===1 ? qsTranslate("Scalar", " quadro") : qsTranslate("Scalar", " quadros")); color: Theme.secondary; font.pixelSize: Theme.caption }
        }
        IconButton { objectName: "editFolder_"+root.folderId; visible: root.folderId!==""; compact: true; iconName: "pen"; label: qsTranslate("Scalar", "Nome e cor da pasta"); onClicked: root.editRequested() }
    }
    TapHandler {
        acceptedButtons: Qt.RightButton
        onTapped: eventPoint => root.contextRequested(eventPoint.position.x,eventPoint.position.y)
    }
    DropArea {
        id: drop; anchors.fill: parent; keys: ["scalar-project"]
        onDropped: event => {
            if(!event.source || !event.source.projectId)return
            const project=event.source.projectId,folder=root.folderId
            event.accept()
            Qt.callLater(function(){ App.moveProjectToFolder(project,folder) })
        }
    }
}
