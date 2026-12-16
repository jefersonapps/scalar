import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Scalar 1.0
import "../theme"
Rectangle {
    id: root
    property string activeFolder: ""
    property string viewMode: "folder"
    property var expanded: ({})
    readonly property var sectionModes: ["folder","recent","all","settings","backup","trash"]
    readonly property string selectionKey: viewMode==="folder" && activeFolder!=="" ? activeFolder : viewMode
    property string previousSelection: ""
    property bool ready: false
    function selectionButton(key) {
        const section=sectionModes.indexOf(key)
        if(section>=0)return sections.itemAt(section)
        const folder=treeRows.findIndex(row=>row.folder.id===key)
        return folder>=0 ? folderItems.itemAt(folder) : null
    }
    function animateSelection() {
        const old=selectionButton(previousSelection),next=selectionButton(selectionKey)
        if(ready && old && next && old!==next){
            const direction=next.mapToItem(root,0,0).y>=old.mapToItem(root,0,0).y ? 1 : -1
            old.animateIndicator(false,direction);next.animateIndicator(true,direction)
        }
        previousSelection=selectionKey
    }
    onSelectionKeyChanged: Qt.callLater(animateSelection)
    Component.onCompleted: { previousSelection=selectionKey;ready=true }
    signal sectionRequested(string mode)
    signal folderRequested(string folderId)
    signal folderContextRequested(string folderId, real x, real y)
    color: Theme.surface
    readonly property var treeRows: {
        const folders=App.folders, rows=[], stack=folders.filter(folder=>folder.parentId==="").reverse().map(folder=>({folder:folder,depth:0}))
        const visited={}
        while(stack.length){
            const item=stack.pop(),folder=item.folder
            if(visited[folder.id])continue
            visited[folder.id]=true; rows.push({folder:folder,depth:item.depth})
            if(root.expanded[folder.id])folders.filter(child=>child.parentId===folder.id).reverse().forEach(child=>stack.push({folder:child,depth:item.depth+1}))
        }
        return rows
    }
    function revealFolder(folderId) {
        const next=Object.assign({},expanded),visited={}
        let current=App.folders.find(folder=>folder.id===folderId)
        while(current && !visited[current.id]) { visited[current.id]=true; next[current.id]=true; current=App.folders.find(folder=>folder.id===current.parentId) }
        expanded=next
    }
    onActiveFolderChanged: revealFolder(activeFolder)
    ColumnLayout {
        anchors.fill: parent; anchors.margins: Theme.panelPadding; spacing: Theme.xs
        RowLayout {
            Layout.fillWidth: true; Layout.leftMargin: Theme.panelPadding; Layout.topMargin: Theme.sm; Layout.bottomMargin: Theme.lg; spacing: Theme.groupGap
            ApplicationLogo { Layout.preferredWidth: 36; Layout.preferredHeight: 36 }
            Text { text: "Scalar"; color: Theme.text; font.pixelSize: Theme.heading; font.weight: Font.DemiBold }
        }
        Repeater {
            id: sections
            model: [{label:qsTranslate("Scalar", "Início"),icon:"home",mode:"folder"},{label:qsTranslate("Scalar", "Recentes"),icon:"page",mode:"recent"},{label:qsTranslate("Scalar", "Todos os quadros"),icon:"background",mode:"all"},{label:qsTranslate("Scalar", "Configurações"),icon:"settings",mode:"settings"},{label:"Backup",icon:"save",mode:"backup"},{label:qsTranslate("Scalar", "Lixeira"),icon:"trash",mode:"trash"}]
            SidebarButton {
                required property var modelData
                objectName: "sidebarSection_"+modelData.mode
                text: modelData.label; iconName: modelData.icon
                Layout.fillWidth: true; Layout.preferredHeight: implicitHeight
                selected: root.activeFolder===""&&root.viewMode===modelData.mode
                onClicked: root.sectionRequested(modelData.mode)
            }
        }
        RowLayout {
            Layout.fillWidth: true; Layout.topMargin: Theme.lg; Layout.bottomMargin: Theme.xs; Layout.leftMargin: Theme.panelPadding
            Text { text: qsTranslate("Scalar", "Pastas"); color: Theme.secondary; font.pixelSize: Theme.caption; font.weight: Font.Medium }
            Item { Layout.fillWidth: true }
        }
        Flickable {
            id: folderScroll
            Layout.fillWidth: true; Layout.fillHeight: true; clip: true
            contentWidth: width
            contentHeight: foldersColumn.implicitHeight
            boundsBehavior: Flickable.StopAtBounds
            boundsMovement: Flickable.StopAtBounds
            flickableDirection: Flickable.VerticalFlick
            pixelAligned: true
            ScrollBar.vertical: OverlayScrollBar { x: folderScroll.width-width; y: 0; height: folderScroll.height }
            ColumnLayout {
                id: foldersColumn
                width: folderScroll.width; spacing: Theme.xs
                Repeater {
                    id: folderItems
                    model: root.treeRows
                    SidebarButton {
                        id: folderRow
                        required property var modelData
                        objectName: "sidebarFolder_"+importFolderId
                        readonly property string importFolderId: modelData.folder.id
                        property bool importDropActive: false
                        Layout.fillWidth: true; Layout.preferredHeight: implicitHeight
                        text: modelData.folder.name; iconName: "folder"; iconColor: modelData.folder.color
                        depth: modelData.depth
                        selected: root.viewMode==="folder" && root.activeFolder===modelData.folder.id
                        dropHighlighted: importDropActive || drop.containsDrag
                        dropColor: modelData.folder.color
                        expandable: modelData.folder.childCount>0
                        expanded: !!root.expanded[modelData.folder.id]
                        onExpansionRequested: { const next=Object.assign({},root.expanded); next[modelData.folder.id]=!next[modelData.folder.id]; root.expanded=next }
                        Accessible.name: qsTranslate("Scalar", "Abrir pasta ")+modelData.folder.name
                        onClicked: { root.revealFolder(modelData.folder.id); root.folderRequested(modelData.folder.id) }
                        TapHandler {
                            acceptedButtons: Qt.RightButton
                            onTapped: eventPoint => {
                                const point=folderRow.mapToItem(root,eventPoint.position.x,eventPoint.position.y)
                                root.folderContextRequested(folderRow.modelData.folder.id,point.x,point.y)
                            }
                        }
                        DropArea {
                            id: drop; anchors.fill: parent; keys: ["scalar-project"]
                            onDropped: event => { if(!event.source || !event.source.projectId)return; const id=event.source.projectId,folder=parent.modelData.folder.id; event.accept(); Qt.callLater(function(){App.moveProjectToFolder(id,folder)}) }
                        }
                    }
                }
                Text { visible: App.folders.length===0; text: qsTranslate("Scalar", "Organize seus quadros\ncriando uma pasta."); color: Theme.secondary; font.pixelSize: Theme.caption; wrapMode: Text.WordWrap; Layout.fillWidth: true; Layout.leftMargin: Theme.panelPadding; Layout.rightMargin: Theme.panelPadding }
            }
        }
        Text { text: qsTranslate("Scalar", "Salvo neste dispositivo"); color: Theme.secondary; font.pixelSize: Theme.caption; wrapMode: Text.WordWrap; Layout.fillWidth: true; Layout.leftMargin: Theme.panelPadding; Layout.rightMargin: Theme.panelPadding; Layout.topMargin: Theme.sm; Layout.bottomMargin: Theme.sm }
    }
    Rectangle { anchors.right: parent.right; width: Theme.hairline; height: parent.height; color: Theme.border }
}
