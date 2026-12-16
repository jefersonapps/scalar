import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Scalar 1.0
import "../theme"
AbstractButton {
    id: root
    objectName: "projectCard_" + projectId
    property string projectName: ""
    property string projectId: ""
    property string projectPath: ""
    property string updated: ""
    property url thumbnail: ""
    signal editRequested()
    signal contextRequested(real x, real y)
    implicitWidth: Theme.cardWidth
    implicitHeight: Theme.cardHeight
    hoverEnabled: true
    Accessible.name: qsTranslate("Scalar", "Abrir ") + projectName
    background: Rectangle {
        color: root.hovered ? Theme.hover : Theme.surface
        radius: Theme.radiusLarge
        border.color: root.hovered ? Theme.accent : Theme.border
        Behavior on color { ColorAnimation { duration: Theme.fast } }
    }
    contentItem: ColumnLayout {
        anchors.margins: Theme.md
        spacing: Theme.md
        Rectangle {
            Layout.fillWidth: true; Layout.fillHeight: true
            color: Theme.thumbnailSurface; radius: Theme.radiusMedium; clip: true
            Image { id: preview; anchors.fill: parent; anchors.margins: Theme.sm; source: Thumbnails.projectUrl(root.thumbnail, root.projectPath); fillMode: Image.PreserveAspectFit; asynchronous: true; cache: false }
            Icon { anchors.centerIn: parent; name: "page"; color: Theme.secondary; visible: preview.status !== Image.Ready }
        }
        RowLayout {
            Layout.fillWidth: true
            ColumnLayout {
                Layout.fillWidth: true; spacing: Theme.xs
                ProjectTitle {
                    objectName: "projectCardTitle"
                    Layout.minimumWidth: 0
                    Layout.fillWidth: true
                    text: root.projectName
                }
                Text { text: new Date(root.updated).toLocaleString(Qt.locale(App.localeName), App.localeName === "en_US" ? "MMM d · h:mm AP" : "dd MMM · hh:mm"); color: Theme.secondary; font.pixelSize: Theme.caption }
            }
            IconButton { objectName: "editProjectButton_"+root.projectId; iconName: "pen"; label: qsTranslate("Scalar", "Editar ") + root.projectName; enabled: !App.busy; onClicked: root.editRequested() }
        }
    }
    padding: Theme.lg
    TapHandler {
        acceptedButtons: Qt.RightButton
        onTapped: eventPoint => root.contextRequested(eventPoint.position.x,eventPoint.position.y)
    }
    DragHandler {
        id: dragHandler; target: null
        acceptedButtons: Qt.LeftButton
        onActiveChanged: { if(active)dragPreview.Drag.active=true; else dragPreview.Drag.drop() }
    }
    Rectangle {
        id: dragPreview
        parent: Overlay.overlay
        visible: dragHandler.active
        width: Theme.folderCardWidth; height: Theme.touch; radius: Theme.radiusMedium
        color: Theme.surface; border.color: Theme.accent; border.width: Theme.focusBorder
        x: root.mapToItem(parent,dragHandler.centroid.position).x-width/2
        y: root.mapToItem(parent,dragHandler.centroid.position).y-height/2
        Drag.source: root; Drag.keys: ["scalar-project"]; Drag.hotSpot.x: width/2; Drag.hotSpot.y: height/2
        Text { clip: true; anchors.fill: parent; anchors.margins: Theme.md; text: root.projectName; elide: Text.ElideNone; color: Theme.text; font.pixelSize: Theme.body; verticalAlignment: Text.AlignVCenter }
    }
}
