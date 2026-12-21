import QtQuick
import QtQuick.Controls
import Scalar 1.0
import "../theme"

Rectangle {
    id: root
    required property var canvas
    property bool editing: false
    property bool handHeld: false
    HoverHandler {
        enabled: !root.editing
        cursorShape: !root.handHeld ? Qt.ArrowCursor : view.dragging ? Qt.ClosedHandCursor : Qt.OpenHandCursor
    }
    function activateAt(position) {
        if (!visible || !editing || pendingEdit) return
        const x = position.x + view.contentX, y = position.y + view.contentY
        const index = view.indexAt(vertical ? y : x)
        if (index === App.currentPage) return
        const paper = view.paperAt(index)
        if (!paper) return
        const dx = x - view.paperLeft(paper), dy = y - view.paperTop(paper)
        if (dx >= 0 && dx < paper.w && dy >= 0 && dy < paper.h) editPage(index)
    }
    color: editing ? "transparent" : Theme.workspace
    property var pendingEdit: null
    function editPage(index) {
        const paper = view.paperAt(index)
        if (!paper || App.pageLoading) return
        pendingEdit = {index, origin: Qt.point(view.paperLeft(paper) - view.contentX,
                                              view.paperTop(paper) - view.contentY), width: paper.w}
        App.selectPage(index)
        finishEdit()
    }
    function finishEdit() {
        if (!pendingEdit || App.pageLoading) return
        const target = pendingEdit
        pendingEdit = null
        if (App.currentPage !== target.index) return
        canvas.alignPageToViewport(target.origin, target.width)
        pageRequested(target.index)
    }
    function followCanvas() {
        if (!visible || !editing || pendingEdit) return
        const base = view.layout.papers[App.currentPage]
        if (!base || base.w <= 0) return
        const origin = canvas.screenPoint(Qt.point(0, 0))
        zoom = (canvas.screenPoint(Qt.point(App.pageWidth, 0)).x - origin.x) / base.w
        const paper = view.paperAt(App.currentPage)
        view.contentX = view.paperLeft(paper) - origin.x
        view.contentY = view.paperTop(paper) - origin.y
    }
    onEditingChanged: {
        view.cancelFlick()
        if (editing) {
            followCanvas()
            Qt.callLater(view.requestVisible)
        }
        else if (visible) view.showCurrentPage()
    }
    Connections {
        target: root.canvas
        function onViewChanged() { root.followCanvas() }
    }
    Connections {
        target: App
        function onChanged() { if (root.pendingEdit) root.finishEdit() }
        function onPagesChanged() { if (root.visible) view.pages = App.pageSnapshot() }
    }
    property bool vertical: true
    signal pageRequested(int index)
    property real zoom: 1
    readonly property int visiblePage: view.indexAt(view.position + view.viewport / 2)
    function showPage(index) { view.showPage(index) }
    function zoomBy(factor) { setZoom(zoom * factor) }
    function fitPage() {
        const page = view.pages[visiblePage]
        if (!page) return
        setZoom(vertical ? Math.min(1, view.paperHeight * page.widthMm / (view.paperWidth * page.heightMm)) : 1)
        view.showPage(visiblePage)
    }
    function setZoom(value, x = view.width / 2, y = view.height / 2) {
        const index = view.indexAt(view.position + (vertical ? y : x))
        const old = view.paperAt(index)
        if (!old) return
        const fractionX = (view.contentX + x - view.paperLeft(old)) / old.w
        const fractionY = (view.contentY + y - view.paperTop(old)) / old.h
        view.cancelFlick()
        zoom = Math.max(0.05, Math.min(8, value))
        const paper = view.paperAt(index)
        view.contentX = view.clampX(view.paperLeft(paper) + fractionX * paper.w - x)
        view.contentY = view.clampY(view.paperTop(paper) + fractionY * paper.h - y)
    }

    Component.onCompleted: {
        if (visible && !view.pages.length) {
            view.pages = App.pageSnapshot()
            Qt.callLater(view.showCurrentPage)
        }
    }
    onVisibleChanged: {
        view.pages = visible ? App.pageSnapshot() : []
        if (visible) Qt.callLater(view.showCurrentPage)
        else {
            activePages.clear()
            App.requestReadingPreviews(-1, -1)
        }
    }
    onVerticalChanged: if (visible) Qt.callLater(view.showCurrentPage)

    Flickable {
        id: view
        anchors.fill: parent
        objectName: "arrangedPages"
        interactive: !root.editing
        // In edit mode the canvas owns the entire pointer sequence, including
        // the down event on an adjacent sheet.
        enabled: !root.editing
        readonly property int orientation: root.vertical ? Qt.Vertical : Qt.Horizontal
        // Take a value snapshot once. Indexing a QML sequence property can
        // invoke the C++ list getter again for every page in the layout.
        property var pages: []
        readonly property var previews: root.visible ? App.readingPreviews : ({})
        readonly property real paperWidth: Math.max(1, Math.min(width - Theme.xl, 760))
        readonly property real paperHeight: Math.max(1, height - Theme.xl)
        // Prefix sums are independent of zoom. Gaps stay fixed in screen pixels.
        readonly property var layout: {
            const papers = []
            let offset = 0
            for (const page of pages) {
                const scale = root.vertical ? paperWidth / page.widthMm
                    : Math.min(paperWidth / page.widthMm, paperHeight / page.heightMm)
                const w = page.widthMm * scale
                const h = page.heightMm * scale
                const extent = root.vertical ? h : w
                papers.push({offset, extent, w, h})
                offset += extent
            }
            return {papers, extent: offset}
        }
        readonly property real totalExtent: offsetAt(layout.papers.length, layout.extent)
        function offsetAt(index, base) { return Theme.sm + index * Theme.md + base * root.zoom }
        function paperAt(index) {
            const paper = layout.papers[index]
            if (!paper) return null
            return {offset: offsetAt(index, paper.offset), w: paper.w * root.zoom, h: paper.h * root.zoom}
        }
        readonly property real position: root.vertical ? contentY : contentX
        readonly property real viewport: root.vertical ? height : width
        readonly property int firstVisible: indexAt(position)
        readonly property int lastVisible: indexAt(position + viewport)
        contentWidth: root.vertical ? width + Math.max(0, paperWidth * (root.zoom - 1)) : Math.max(width, totalExtent)
        contentHeight: Math.max(height, root.vertical ? totalExtent : paperHeight * root.zoom + Theme.xl)
        flickableDirection: Flickable.AutoFlickIfNeeded
        function paperLeft(paper) { return root.vertical ? (contentWidth - paper.w) / 2 : paper.offset }
        function paperTop(paper) { return root.vertical ? paper.offset : (contentHeight - paper.h) / 2 }
        function clampX(x) { return Math.max(0, Math.min(contentWidth - width, x)) }
        function clampY(y) { return Math.max(0, Math.min(contentHeight - height, y)) }
        boundsBehavior: Flickable.StopAtBounds
        clip: true

        function indexAt(position) {
            let first = 0
            let end = layout.papers.length
            while (first < end) {
                const mid = Math.floor((first + end) / 2)
                const paper = layout.papers[mid]
                if (offsetAt(mid, paper.offset + paper.extent) <= position) first = mid + 1
                else end = mid
            }
            return Math.min(first, layout.papers.length - 1)
        }
        function showCurrentPage() {
            if (root.editing) {
                root.followCanvas()
                requestVisible()
            }
            else showPage(App.currentPage)
        }
        function showPage(index) {
            const paper = paperAt(index)
            if (!root.visible || !paper) return
            if (root.vertical) {
                contentY = clampY(paper.offset - Theme.sm)
                contentX = (contentWidth - width) / 2
            } else {
                contentX = clampX(paper.offset - Theme.sm)
                contentY = (contentHeight - height) / 2
            }
            requestVisible()
        }
        ListModel { id: activePages }
        readonly property int instantiatedPages: activePages.count
        function requestVisible() {
            if (!root.visible || firstVisible < 0 || viewport <= 0) return
            const start = Math.max(0, firstVisible - 1)
            const end = Math.min(lastVisible + 2, pages.length - 1)
            // Retain overlapping delegates and their GPU textures during scrolling.
            while (activePages.count && activePages.get(0).pageIndex < start)
                activePages.remove(0)
            while (activePages.count && activePages.get(activePages.count - 1).pageIndex > end)
                activePages.remove(activePages.count - 1)
            while (activePages.count && activePages.get(0).pageIndex > start)
                activePages.insert(0, {pageIndex: activePages.get(0).pageIndex - 1})
            for (let i = start + activePages.count; i <= end; ++i)
                activePages.append({pageIndex: i})
            App.requestReadingPreviews(firstVisible, end, root.editing ? App.currentPage : -1)
            refine.restart()
        }
        Timer {
            id: refine
            interval: 180
            onTriggered: {
                if (!root.visible || view.firstVisible < 0) return
                let edge = 0
                for (let i = view.firstVisible; i <= view.lastVisible; ++i) {
                    const paper = view.paperAt(i)
                    if (paper) edge = Math.max(edge, paper.w, paper.h)
                }
                App.refineReadingPreviews(view.firstVisible, view.lastVisible,
                                          Math.ceil(edge * root.Screen.devicePixelRatio / 256) * 256)
            }
        }
        onContentXChanged: refine.restart()
        onContentYChanged: refine.restart()
        Connections { target: root; function onZoomChanged() { refine.restart() } }
        onFirstVisibleChanged: Qt.callLater(requestVisible)
        onLastVisibleChanged: Qt.callLater(requestVisible)
        onLayoutChanged: {
            if (root.editing) Qt.callLater(root.followCanvas)
            Qt.callLater(requestVisible)
        }
        Connections { target: App; function onPageChanged() { Qt.callLater(view.showCurrentPage) } }
        WheelHandler {
            enabled: !root.editing
            parent: view.contentItem
            target: null
            acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
            onWheel: wheel => {
                const delta = wheel.pixelDelta.y || wheel.pixelDelta.x || (wheel.angleDelta.y || wheel.angleDelta.x) / 120 * 60
                if (wheel.modifiers & Qt.AltModifier || (!wheel.angleDelta.y && !wheel.pixelDelta.y))
                    view.contentX = view.clampX(view.contentX - delta)
                else if (wheel.modifiers & Qt.ControlModifier || wheel.pixelDelta.y) {
                    if (root.vertical) view.contentY = view.clampY(view.contentY - delta)
                    else view.contentX = view.clampX(view.contentX - delta)
                } else {
                    const cursor = view.contentItem.mapToItem(view, wheel.x, wheel.y)
                    root.setZoom(root.zoom * Math.pow(1.05, wheel.angleDelta.y / 120), cursor.x, cursor.y)
                }
                wheel.accepted = true
            }
        }
        Repeater {
            model: activePages
            delegate: Loader {
                id: sheet
                required property int pageIndex
                readonly property var page: view.pages[pageIndex]
                readonly property var paper: view.paperAt(pageIndex)
                active: !!page && (!root.editing || pageIndex !== App.currentPage)
                x: paper ? view.paperLeft(paper) : 0
                y: paper ? view.paperTop(paper) : 0
                width: paper?.w ?? 0
                height: paper?.h ?? 0
                sourceComponent: AbstractButton {
                    objectName: "arrangedPage_" + sheet.pageIndex
                    padding: 0
                    Accessible.name: qsTranslate("Scalar", "Editar página %1").arg(sheet.pageIndex + 1)
                    enabled: !root.handHeld && !App.documentBusy
                    // Selecting this page unloads the button. Let Qt release the pointer first.
                    onClicked: Qt.callLater(root.editPage, sheet.pageIndex)
                    background: Rectangle { color: sheet.page?.pdf ? "white" : Theme.thumbnailSurface }
                    contentItem: Item {
                        Loader {
                            id: preview
                            anchors.fill: parent
                            active: sheet.page !== undefined && view.previews[sheet.page.id] !== undefined
                            sourceComponent: ReadingPage {
                                objectName: "readingImage_" + sheet.pageIndex
                                image: previewFor(view.previews, sheet.page?.id ?? "")
                            }
                        }
                        Text {
                            anchors.centerIn: parent
                            visible: preview.item !== null && !preview.item.ready
                            text: qsTranslate("Scalar", "Não foi possível abrir a página.")
                            color: sheet.page?.pdf ? "#53565c" : Theme.secondary
                            font.pixelSize: Theme.caption
                        }
                    }
                }
            }
        }
        ScrollBar.vertical: ScrollBar { visible: !root.editing }
        ScrollBar.horizontal: ScrollBar { visible: !root.editing }
    }
}
