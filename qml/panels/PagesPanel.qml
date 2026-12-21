import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../components" as C
import "../theme"
C.GlassPopover {
    id: root
    objectName: "pagesPanel"
    width: Math.min(Theme.pagesPanelWidth,parent.width-Theme.xxl)
    property bool updatingPages: false
    property var pageIndices: ({})
    property real maximumPanelHeight: parent.height-Theme.topbarHeight-Theme.section*2
    ListModel { id: pagesModel; dynamicRoles: true }
    function refreshPages() {
        const pages=App.pageSnapshot()
        const indices = {}
        updatingPages=true
        if(pagesModel.count>pages.length)pagesModel.remove(pages.length,pagesModel.count-pages.length)
        for(let i=0;i<pages.length;++i){
            indices[pages[i].id] = i
            if(i>=pagesModel.count){pagesModel.append({page: pages[i]});continue}
            const previous=pagesModel.get(i).page,next=pages[i]
            if(previous.id!==next.id || previous.index!==next.index || previous.thumbnail!==next.thumbnail
                || previous.widthMm!==next.widthMm || previous.heightMm!==next.heightMm
                || previous.pdf!==next.pdf || previous.infinite!==next.infinite)
                pagesModel.setProperty(i,"page",next)
        }
        pageIndices = indices
        updatingPages=false
        Qt.callLater(requestVisibleThumbnails)
    }
    Connections {
        target: App
        function onPagesChanged() { if (root.visible) root.refreshPages() }
        function onPageThumbnailChanged(id, thumbnail) {
            if (!root.visible) return
            const i = root.pageIndices[id]
            if (i === undefined) return
            const page = pagesModel.get(i).page
            pagesModel.setProperty(i, "page", Object.assign({}, page, {thumbnail}))
        }
    }
    function requestVisibleThumbnails() {
        if(!root.visible || root.updatingPages || grid.cellHeight<=0)return
        App.requestPageThumbnails(Math.max(0,Math.floor(grid.contentY/grid.cellHeight)*2-2),Math.ceil(grid.height/grid.cellHeight)*2+6)
    }
    onAboutToShow: refreshPages()
    contentItem: ColumnLayout {
        spacing: Theme.controlGap
        RowLayout {
            id: heading
            Text { text: qsTranslate("Scalar", "Páginas · ") + App.pageCount; color: Theme.text; font.pixelSize: Theme.body; font.weight: Font.DemiBold; Layout.fillWidth: true }
            C.IconButton { compact: true; iconName: "close"; label: qsTranslate("Scalar", "Fechar páginas"); onClicked: root.close() }
        }
        GridView {
            id: grid
            objectName: "pagesGrid"
            onContentYChanged: root.requestVisibleThumbnails()
            onHeightChanged: root.requestVisibleThumbnails()
            Layout.fillWidth: true; Layout.preferredHeight: Math.max(0,Math.min(Theme.pageTileHeight*2+Theme.lg,root.maximumPanelHeight-root.padding*2-heading.implicitHeight-actions.implicitHeight-Theme.controlGap*2))
            clip: true; cellWidth: width/2; cellHeight: Theme.pageTileHeight+Theme.sm
            model: pagesModel
            delegate: C.PageThumbnail {
                required property var model
                objectName: "pageThumbnail_" + pageData.index
                width: grid.cellWidth-Theme.sm; height: Theme.pageTileHeight
                pageData: model.page; selected: pageData.index === App.currentPage; enabled: !App.documentBusy
                onClicked: App.selectPage(pageData.index)
                C.IconButton {
                    objectName: "deletePageButton_" + pageData.index
                    z: 2
                    anchors.top: parent.top; anchors.right: parent.right; anchors.margins: Theme.xs
                    compact: true; iconName: "trash"; label: qsTranslate("Scalar", "Excluir página ") + (pageData.index + 1)
                    implicitWidth: 26; implicitHeight: 26; padding: 5
                    contentItem: C.Icon { name: "trash"; implicitWidth: 16; implicitHeight: 16; color: Theme.text }
                    background: Rectangle {
                        radius: Theme.radiusMedium
                        color: parent.down ? Theme.pressed : parent.hovered ? Theme.hover : Theme.surface
                        border.width: Theme.hairline; border.color: Theme.border
                    }
                    onClicked: App.deletePage(pageData.index)
                }
            }
            ScrollBar.vertical: ScrollBar {}
        }
        RowLayout {
            id: actions
            C.ActionButton { objectName: "addPageButton"; text: qsTranslate("Scalar", "Nova página"); iconName: "pageAdd"; Layout.fillWidth: true; enabled: !App.documentBusy && App.pageCount < 1000; onClicked: App.addPage() }
            C.ActionButton { text: qsTranslate("Scalar", "Duplicar"); iconName: "duplicate"; enabled: !App.documentBusy && App.pageCount < 1000; onClicked: App.duplicatePage() }
        }
    }
}
