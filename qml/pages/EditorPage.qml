import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import Scalar 1.0
import "../components" as C
import "../toolbars"
import "../panels"
import "../theme"
import "../dialogs"
Item {
    id: root
    property bool arrangementOpen: false
    function editVisiblePage() {
        if (arrangementOpen && reader.visiblePage >= 0)
            reader.editPage(reader.visiblePage)
    }
    readonly property var zoomTarget: arrangementOpen ? reader : board
    property int lastArrangement: -1
    function syncPageArrangement() {
        if (lastArrangement === App.pageArrangement) return
        lastArrangement = App.pageArrangement
        arrangementOpen = App.pageArrangement !== 0
    }
    Component.onCompleted: syncPageArrangement()
    Connections {
        target: App
        function onPagesChanged() { root.syncPageArrangement() }
        function onPdfImported() { root.arrangementOpen = App.pageArrangement !== 0 }
    }
    readonly property bool popupVisible: toolOptions.textPopupOpen || properties.popupOpen
        || backgroundOptions.popupOpen || selectionDetails.popupOpen || constructionTimeline.popupOpen
        || fileOptions.visible || importMenu.visible || shapePicker.visible || selectionMenu.visible
    property bool popupBlocksBoard: false
    onPopupVisibleChanged: {
        if(popupVisible)popupBlocksBoard=true
        else Qt.callLater(function(){ if(!root.popupVisible)root.popupBlocksBoard=false })
    }
    readonly property var recorder: App.constructionRecorder
    property bool overlaysOpen: false
    property bool browserOpen: false
    property bool browserCreated: false
    property real browserPreferredWidth: width/3
    readonly property real browserWidth: browserOpen ? Math.min(Math.max(300,browserPreferredWidth),Math.max(300,width-320)) : 0
    property string detailsMode: ""
    property real detailsPreferredWidth: 360
    readonly property bool detailsOpen: detailsMode!==""
    readonly property real detailsWidth: detailsOpen ? Math.min(Math.max(300,detailsPreferredWidth),Math.max(300,width-320)) : 0
    readonly property real rightDockWidth: browserOpen ? browserWidth : detailsWidth
    function openDetails(mode) {
        if(mode==="tool" && !toolOptions.hasDetails)return
        board.cancelStroke();browserOpen=false;detailsMode=mode;contextMode="tool"
        if(mode==="background")backgroundOptions.initialize()
        board.forceActiveFocus()
    }
    function closeDetails() { detailsMode="";board.forceActiveFocus() }
    function toggleDetails(mode) { if(detailsMode===mode)closeDetails();else openDetails(mode) }
    function toggleBrowser() { detailsMode="";browserCreated=true;browserOpen=!browserOpen;if(!browserOpen)board.forceActiveFocus() }
    onBrowserOpenChanged: if(browserOpen)detailsMode=""
    readonly property bool browserFocused: browserOpen && browserLoader.item && browserLoader.item.browserFocused
    function popupOverlapsBrowser(popup) {
        if(!popup.visible || !popup.parent)return false
        const point=popup.parent.mapToItem(root,popup.x,popup.y)
        return point.x < browserLoader.x+browserLoader.width && point.x+popup.width > browserLoader.x
            && point.y < browserLoader.y+browserLoader.height && point.y+popup.height > browserLoader.y
    }
    function closeBrowser() { browserOpen=false;board.forceActiveFocus() }
    function exportSelection(svg) {
        selectionMenu.close()
        selectionExport.svg = svg
        selectionExport.open()
    }
    FileDialog {
        id: selectionExport
        objectName: "selectionExportFileDialog"
        property bool svg: false
        title: svg ? qsTranslate("Scalar", "Exportar seleção como SVG") : qsTranslate("Scalar", "Exportar seleção como PDF")
        fileMode: FileDialog.SaveFile
        defaultSuffix: svg ? "svg" : "pdf"
        nameFilters: svg ? ["SVG (*.svg)"] : ["PDF (*.pdf)"]
        onAccepted: board.exportSelection(selectedFile, svg)
    }
    C.GlassPopover {
        id: selectionMenu
        objectName: "selectionContextMenu"
        width: board.selectedCount>1 ? 400 : 300
        contentItem: ColumnLayout {
            spacing: Theme.menuGap
            C.MenuAction { objectName: "contextCopySelectionButton"; text: qsTranslate("Scalar", "Copiar seleção"); iconName: "duplicate"; Layout.fillWidth: true; enabled: board.fragmentSelected || board.selectedCount>0; onClicked: {board.copySelection();selectionMenu.close()} }
            C.MenuAction { objectName: "contextCutSelectionButton"; text: qsTranslate("Scalar", "Recortar seleção"); iconName: "fragment"; Layout.fillWidth: true; enabled: board.fragmentSelected || board.selectedCount>0; onClicked: {board.cutSelection();selectionMenu.close()} }
            C.MenuAction { objectName: "contextPasteSelectionButton"; text: qsTranslate("Scalar", "Colar aqui"); Layout.fillWidth: true; onClicked: {selectionMenu.close();board.pasteSelection(true)} }
            C.MenuAction { objectName: "contextClearSelectionButton"; text: qsTranslate("Scalar", "Desfazer seleção"); Layout.fillWidth: true; enabled: board.fragmentSelected || board.selectedCount>0; onClicked: {board.clearSelection();selectionMenu.close()} }
            Text { visible: !board.fragmentSelected && board.selectedCount>0; text: board.selectedCount>1 ? qsTranslate("Scalar", "Alinhar entre os elementos") : (App.pageInfinite ? qsTranslate("Scalar", "Alinhar na área visível") : qsTranslate("Scalar", "Alinhar na página")); color: Theme.secondary; font.pixelSize: Theme.caption }
            C.SelectionAlignmentControls { visible: !board.fragmentSelected && board.selectedCount>0; canvas: board; showReference: true }
            C.SelectionDistributionControls { canvas: board }
            C.MenuAction { text: qsTranslate("Scalar", "Cortar imagem"); iconName: "crop"; visible: board.selectionName==="Imagem"; Layout.fillWidth: true; onClicked: {selectionMenu.close();board.beginImageCrop()} }
            C.MenuAction { objectName: "contextExportSelectionPdfButton"; text: qsTranslate("Scalar", "Exportar como PDF"); visible: !board.fragmentSelected && board.selectedCount>0; Layout.fillWidth: true; enabled: !App.exporting; onClicked: root.exportSelection(false) }
            C.MenuAction { objectName: "contextExportSelectionSvgButton"; text: qsTranslate("Scalar", "Exportar como SVG"); visible: !board.fragmentSelected && board.selectedCount>0; Layout.fillWidth: true; enabled: !App.exporting; onClicked: root.exportSelection(true) }
        }
    }
    property var pressedTogglePanel: null
    function rememberPanelTrigger(position) {
        pressedTogglePanel=null
        const triggers=[[shapePicker,toolbar.shapesButton],[fileOptions,fileButton],[pagesPanel,navigator.overviewButton]]
        for(const pair of triggers){
            const button=pair[1],local=button.mapFromItem(null,position.x,position.y)
            if(pair[0].expanded && button.visible && button.enabled && button.contains(local)){pressedTogglePanel=pair[0];break}
        }
    }
    function togglePanel(panel) {
        if(panel.expanded || pressedTogglePanel===panel)panel.close()
        else panel.open()
        pressedTogglePanel=null
    }
    property var afterTextEdit: null
    function finishTextThen(action) {
        if(inlineText.active){afterTextEdit=action;inlineText.finish()}
        else action()
    }
    function prepareToClose() {
        if(!inlineText.active)return true
        finishTextThen(function(){root.Window.window.close()})
        return false
    }
    function importDroppedProject(url) {
        finishNameEdit()
        if(inlineText.active){afterTextEdit=function(){App.requestImportProject(url)};inlineText.finishForImport()}
        else App.requestImportProject(url)
    }
    readonly property real headerRowHeight: Theme.toolbarHeight
    readonly property real headerHeight: headerRowHeight
    property string contextMode: "tool"
    readonly property bool selectionContext: board.selectedCount>0 && board.tool==="select" && !inlineText.active && !board.imageCropping
    function showToolOptions() { contextMode="tool";board.forceActiveFocus() }
    function toggleContext(mode) {
        if(mode==="background"){if(detailsMode==="background")closeDetails();else openDetails("background");return}
        contextMode=contextMode===mode ? "tool" : mode
        board.forceActiveFocus()
    }
    signal saveAsRequested()
    signal importBoardRequested()
    signal imageRequested()
    signal importPdfRequested()
    signal exportPdfRequested()
    function insertImage(url) { board.importImage(url) }
    function insertImages(urls) { board.importImages(urls) }
    signal backRequested()
    signal fullScreenRequested()
    readonly property bool fullScreen: root.Window.window && root.Window.window.visibility === Window.FullScreen
    function finishNameEdit() {
        if(!projectTitle.editing)return
        const name=projectTitleInput.text
        projectTitle.editing=false
        if(name!==projectTitle.initialInput)App.renameCurrentProject(name)
    }
    TapHandler {
        onTapped: eventPoint => {
            const point=projectTitle.mapFromItem(root,eventPoint.position)
            if(projectTitle.editing && (point.x<0 || point.y<0 || point.x>projectTitle.width || point.y>projectTitle.height))root.finishNameEdit()
            const zoomPoint=zoomControl.mapFromItem(root,eventPoint.position)
            if(zoomControl.editing && (zoomPoint.x<0 || zoomPoint.y<0 || zoomPoint.x>zoomControl.width || zoomPoint.y>zoomControl.height))zoomControl.finish()
        }
    }
    Rectangle { anchors.fill: parent; color: Theme.workspace }
    BoardCanvas {
        id: board
        objectName: "boardCanvas"
        readerActive: root.arrangementOpen && !root.overlaysOpen && !root.popupBlocksBoard && !root.browserFocused && !App.loading
        onReaderHandChanged: pressed => reader.handHeld = pressed
        onPagePointerPressed: position => reader.activateAt(position)
        viewportResizing: dividerDrag.dragging
        anchors.fill: parent
        anchors.topMargin: root.headerHeight
        anchors.rightMargin: root.rightDockWidth>0 ? root.rightDockWidth+6 : 0
        onWindowPointerPressed: position => root.rememberPanelTrigger(position)
        onWindowPointerReleased: Qt.callLater(function(){root.pressedTogglePanel=null})
        controller: App
        wheelZoomEnabled: !root.arrangementOpen && !root.popupBlocksBoard && !root.overlaysOpen && !selectionExport.visible && !inlineText.formattingOpen && !App.loading
        enabled: !root.arrangementOpen && !App.constructionPlayback && !root.overlaysOpen && !root.popupBlocksBoard && !shapePicker.visible && !fileOptions.visible && !selectionExport.visible && !selectionMenu.visible && !inlineText.active && !App.loading && !App.pageImagesLoading && !pagesPanel.visible && !penOptions.colorDialogOpen && !toolOptions.textPopupOpen && !properties.popupOpen && !backgroundOptions.popupOpen
        toolbarExclusion: Qt.rect(toolbar.x, toolbar.y-y, toolbar.width, toolbar.height)
        optionsExclusion: Qt.rect(0,0,0,0)
        tabletInputExclusions: [topbar, toolbar, navigator, constructionTimeline, detailsDock, dividerDrag, compassGuide.lockButton]
        wheelInputExclusions: toolbar.overflowing ? [pagesPanel.background,toolbar] : [pagesPanel.background]
        textSelectionTarget: !root.popupBlocksBoard && !root.overlaysOpen && !selectionExport.visible
                             && !pagesPanel.visible && !App.loading ? inlineText.selectionTarget : null
        onPenTextSelection: (start, end) => inlineText.selectWithPen(start, end)
        onPenWordRequested: inlineText.selectionTarget.selectWord()
        onTextRequested: (position, id) => inlineText.begin(Qt.rect(position.x,position.y,60,18),id)
        onTextPointerRequested: (position, id) => inlineText.beginAtPointer(position,id)
        onTextBoxRequested: box => inlineText.begin(box,"")
        onSelectionContextRequested: position => {
            const point = board.mapToItem(root, position.x, position.y)
            selectionMenu.x = Math.max(Theme.sm, Math.min(point.x, root.width - selectionMenu.width - Theme.sm))
            selectionMenu.y = Math.max(Theme.sm, Math.min(point.y, root.height - selectionMenu.implicitHeight - Theme.sm))
            selectionMenu.open()
        }
        Component.onCompleted: Qt.callLater(restorePageView)
    }
    Item {
        anchors.fill: board
        clip: true
        C.RulerGuide { canvas: board }
        C.ProtractorGuide { canvas: board }
        C.CompassGuide { id: compassGuide; canvas: board }
        C.SelectionOutline {
            objectName: "fragmentSelectionFrame"
            x: board.fragmentSelectionRect.x; y: board.fragmentSelectionRect.y
            width: board.fragmentSelectionRect.width; height: board.fragmentSelectionRect.height
            visible: width>0 && height>0
        }
        Repeater {
            model: board.magneticAnchors
            Rectangle {
                required property var modelData
                x: modelData.x-width/2; y: modelData.y-height/2
                width: 16; height: 16; radius: 8
                color: "transparent"; border.width: 2; border.color: Theme.accent
            }
        }
        C.SegmentAngleGuide { canvas: board; anchors.fill: parent }
        Repeater {
            model: board.sectorAngles
            C.AngleLabel {
                required property var modelData
                objectName: "sectorAngleLabel"
                angle: modelData.angle
                x: modelData.x - width / 2; y: modelData.y - height / 2
            }
        }
        C.SelectionOutline {
            objectName: "selectionFrame"
            x: board.selectionFrame.x; y: board.selectionFrame.y
            width: board.selectionFrame.width; height: board.selectionFrame.height
            rotation: board.selectionRotation; transformOrigin: Item.TopLeft
            visible: !inlineText.active && (width > 0 || height > 0)
            Rectangle {
                visible: board.selectedCount > 0 && !board.imageCropping
                x: parent.width / 2; y: -23
                width: 1; height: 23; color: Theme.accent
            }
        }
        Repeater {
            objectName: "selectionHandleRepeater"
            model: inlineText.active || board.imageCropping ? [] : board.selectionHandles
            Rectangle {
                required property var modelData
                x: modelData.x-Theme.handleSize/2; y: modelData.y-Theme.handleSize/2
                width: Theme.handleSize; height: Theme.handleSize
                radius: modelData.type === "rotate" || modelData.type === "center" ? Theme.handleSize/2 : 3
                color: Theme.surface; border.color: Theme.accent; border.width: Theme.focusBorder
            }
        }
    }
    Rectangle {
        id: eraserIndicator
        objectName: "eraserIndicator"
        property point lastVisiblePosition: Qt.point(0,0)
        function trackPosition() { if(board.eraserVisible)lastVisiblePosition=board.eraserPosition }
        x: board.x+lastVisiblePosition.x-width/2; y: board.y+lastVisiblePosition.y-height/2
        width: board.eraserRadius*2*board.zoom*96/25.4; height: width; radius: width/2
        visible: board.eraserVisible
        color: "#20ffffff"; border.color: Theme.accent; border.width: Theme.hairline
        Connections {
            target: board
            function onSelectionChanged() { eraserIndicator.trackPosition() }
            function onViewChanged() { eraserIndicator.trackPosition() }
        }
    }
    DropArea {
        objectName: "boardImageDropArea"
        anchors.fill: board; enabled: !App.constructionPlayback && !root.overlaysOpen && !selectionExport.visible && !selectionMenu.visible && !inlineText.active
        onEntered: drag => {
            if(drag.hasUrls || drag.formats.indexOf("text/html")>=0) drag.acceptProposedAction()
            else drag.accepted = false
        }
        onDropped: drop => {
            if(drop.hasUrls || drop.formats.indexOf("text/html")>=0) {
                if(drop.hasUrls && drop.urls.length===1 && App.canImportProject(drop.urls[0]))root.importDroppedProject(drop.urls[0])
                else if(drop.hasUrls && drop.urls.length>0 && drop.urls[0].toString().toLowerCase().endsWith(".pdf")) App.inspectPdfFile(drop.urls[0])
                else board.importDroppedImages(drop.hasUrls ? drop.urls : [], drop.getDataAsString("text/html"),Qt.point(drop.x,drop.y))
                drop.accept(Qt.CopyAction)
            }
        }
    }
    Loader {
        id: browserLoader; objectName: "browserPanelLoader"
        anchors.top: parent.top; anchors.topMargin: root.headerHeight
        anchors.right: parent.right; anchors.bottom: parent.bottom
        width: root.browserWidth; visible: root.browserOpen; active: root.browserCreated
        sourceComponent: BrowserPanel {
            resizing: root.browserOpen && dividerDrag.dragging
            suspended: root.overlaysOpen || selectionExport.visible || penOptions.colorDialogOpen || properties.colorDialogOpen || backgroundOptions.colorDialogOpen
                || root.popupOverlapsBrowser(selectionMenu) || root.popupOverlapsBrowser(pagesPanel)
                || root.popupOverlapsBrowser(shapePicker) || root.popupOverlapsBrowser(fileOptions) || root.popupOverlapsBrowser(importMenu)
                || properties.popupMenus.some(p => root.popupOverlapsBrowser(p))
                || backgroundOptions.popupMenus.some(p => root.popupOverlapsBrowser(p))
                || toolOptions.popupMenus.some(p => root.popupOverlapsBrowser(p))
            onCloseRequested: root.closeBrowser()
        }
    }
    Rectangle {
        id: browserDivider; objectName: "browserDivider"
        z: 3
        visible: root.rightDockWidth>0
        anchors.top: board.top; anchors.bottom: board.bottom
        x: board.width; width: 6
        color: dividerDrag.containsMouse || dividerDrag.pressed ? Theme.accent : "transparent"
        Rectangle { anchors.centerIn: parent; width: 3; height: 56; radius: 1.5; color: dividerDrag.containsMouse || dividerDrag.pressed ? Theme.accent : Theme.border }
        MouseArea {
            id: dividerDrag; objectName: "sidePanelResizeHandle"
            anchors.fill: parent; anchors.leftMargin: -24
            preventStealing: true
            hoverEnabled: true; cursorShape: Qt.SplitHCursor
            property real startX: 0
            property real startWidth: 0
            property bool dragging: false
            function resizeAt(mouse) {
                const pointerX=mapToItem(root,mouse.x,mouse.y).x
                const width=Math.max(300,Math.min(root.width-320,startWidth+startX-pointerX))
                if(width===root.rightDockWidth)return
                if(root.browserOpen)root.browserPreferredWidth=width
                else root.detailsPreferredWidth=width
            }
            onPressed: mouse => {
                startX=mapToItem(root,mouse.x,mouse.y).x
                startWidth=root.rightDockWidth
                board.cancelStroke()
                board.forceActiveFocus()
                dragging=true
            }
            onPositionChanged: mouse => { if(dragging && pressed)resizeAt(mouse) }
            onReleased: mouse => {
                if(dragging)resizeAt(mouse)
                dragging=false
            }
            onCanceled: dragging=false
        }
    }
    Rectangle {
        id: detailsDock
        objectName: "editorDetailsDock"
        anchors.top: board.top; anchors.bottom: parent.bottom; anchors.right: parent.right
        width: root.detailsWidth; visible: root.detailsOpen
        color: Theme.surface
        enabled: !App.constructionPlayback
        RowLayout {
            id: detailsHeader
            anchors.top: parent.top; anchors.left: parent.left; anchors.right: parent.right
            anchors.margins: Theme.md; height: 40
            Text { clip: true; Layout.minimumWidth: 0; Layout.fillWidth: true; text: root.detailsMode==="selection" ? qsTranslate("Scalar", "Propriedades da seleção") : root.detailsMode==="background" ? qsTranslate("Scalar", "Fundo e grade") : qsTranslate("Scalar", "Opções da ferramenta"); color: Theme.text; font.pixelSize: Theme.body; font.weight: Font.DemiBold; elide: Text.ElideNone }
            C.IconButton { objectName: "closeDetailsButton"; implicitWidth: 32; implicitHeight: 32; iconName: "close"; label: qsTranslate("Scalar", "Fechar painel"); onClicked: root.closeDetails() }
        }
        SelectionDetails {
            id: selectionDetails
            anchors.top: detailsHeader.bottom; anchors.topMargin: Theme.md
            anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom; anchors.margins: Theme.md
            visible: root.detailsMode==="selection"
            canvas: board
            onExportRequested: svg => root.exportSelection(svg)
        }
        ToolDetails {
            id: toolDetails
            anchors.top: detailsHeader.bottom; anchors.topMargin: Theme.md
            anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom; anchors.margins: Theme.md
            visible: root.detailsMode==="tool"
            canvas: board
        }
        BackgroundOptions {
            id: backgroundOptions
            anchors.top: detailsHeader.bottom; anchors.topMargin: Theme.md
            anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom; anchors.margins: Theme.md
            visible: root.detailsMode==="background"; expanded: visible
            onOpenRequested: root.openDetails("background")
            onCloseRequested: root.closeDetails()
            onPageSizeChanged: board.fitPage()
        }
    }
    RowLayout {
        anchors.top: board.top; anchors.right: board.right; anchors.margins: Theme.lg
        visible: (App.pageImagesLoading || App.pdfPageRendering) && !root.arrangementOpen
        BusyIndicator { objectName: "pageImagesLoadingIndicator"; Layout.alignment: Qt.AlignHCenter; running: visible }
        Text { text: qsTranslate("Scalar", "Carregando página"); color: Theme.text; font.pixelSize: Theme.body }
    }
    RowLayout {
        id: topbar
        anchors.top: parent.top; anchors.left: parent.left; anchors.right: parent.right
        anchors.leftMargin: Theme.lg;anchors.rightMargin: Theme.lg
        height: root.headerRowHeight
        spacing: Theme.sm
        C.IconButton { implicitWidth: 32; implicitHeight: 32; Layout.minimumWidth: implicitWidth; objectName: "editorBackButton"; iconName: "back"; label: qsTranslate("Scalar", "Voltar aos projetos"); enabled: !App.documentBusy; onClicked: root.finishTextThen(function(){ board.cancelStroke();root.backRequested() }) }
        ColumnLayout {
            Layout.preferredWidth: root.width>=1000 ? 120 : 64; Layout.minimumWidth: 48; Layout.maximumWidth: 140; spacing: Theme.xs
            Item {
                id: projectTitle
                Layout.fillWidth: true; implicitHeight: Theme.controlHeight-Theme.md
                property bool editing: false
                property string initialInput: ""
                C.ProjectTitle {
                    objectName: "editorProjectTitle"
                    anchors.fill: parent
                    verticalAlignment: Text.AlignVCenter
                    visible: !projectTitle.editing
                    text: App.projectName
                }
                MouseArea {
                    objectName: "projectTitleArea"
                    anchors.fill: parent
                    visible: !projectTitle.editing
                    cursorShape: Qt.IBeamCursor
                    onClicked: {
                        projectTitleInput.text=App.projectName
                        projectTitle.initialInput=projectTitleInput.text
                        projectTitle.editing=true
                        projectTitleInput.forceActiveFocus()
                        projectTitleInput.selectAll()
                    }
                }
                C.Field {
                    id: projectTitleInput; objectName: "projectTitleInput"
                    anchors.fill: parent; visible: projectTitle.editing; maximumLength: 120
                    onAccepted: { root.finishNameEdit(); board.forceActiveFocus() }
                    onActiveFocusChanged: if(!activeFocus && projectTitle.editing)root.finishNameEdit()
                    Keys.onEscapePressed: { projectTitle.editing=false; board.forceActiveFocus() }
                }
            }
            Text { clip: true; Layout.minimumWidth: 0; text: App.pageInfinite ? qsTranslate("Scalar", "Quadro infinito") : Theme.decimal(App.pageWidth.toFixed(1)) + " × " + Theme.decimal(App.pageHeight.toFixed(1)) + " mm"; color: Theme.secondary; font.pixelSize: Theme.caption; elide: Text.ElideNone; Layout.fillWidth: true }
        }
        Rectangle {
            id: contextStrip
            objectName: "editorContextStrip"
            Layout.fillWidth: true; Layout.minimumWidth: 40; Layout.preferredHeight: 48
            color: "transparent"
            ToolOptionsBar {
                id: toolOptions
                x: Theme.sm; width: parent.width-Theme.sm; height: parent.height
                visible: root.contextMode==="tool" && !root.selectionContext
                enabled: !App.constructionPlayback
                canvas: board; palette: penOptions; textEditor: inlineText
                onCustomColorRequested: penOptions.chooseCustomColor()
                detailsOpen: root.detailsMode==="tool"
                hasDetails: toolDetails.hasOptions && !toolOptions.textContext
                onHasDetailsChanged: Qt.callLater(function(){if(!toolOptions.hasDetails && root.detailsMode==="tool")root.detailsMode=""})
                onMoreRequested: root.toggleDetails("tool")
            }
            SelectionOptionsBar {
                id: properties
                x: Theme.lg; y: Theme.sm; width: parent.width-Theme.lg; height: 32
                visible: root.contextMode==="tool" && root.selectionContext
                enabled: !App.constructionPlayback
                canvas: board; palette: penOptions; textEditor: inlineText
                detailsOpen: root.detailsMode==="selection"
                onMoreRequested: root.toggleDetails("selection")
            }
            C.GlassPopover {
                id: fileOptions; objectName: "fileOptions"
                parent: fileButton
                x: Math.min(0,root.width-fileButton.mapToItem(root,0,0).x-width-Theme.sm)
                y: fileButton.height+Theme.sm
                width: Math.min(300,root.width-Theme.lg*2)
                enabled: !App.constructionPlayback
                contentItem: ColumnLayout {
                spacing: Theme.menuGap
                C.MenuAction { objectName: "newBoardInFolderButton"; Layout.fillWidth: true; text: qsTranslate("Scalar", "Novo quadro"); iconName: "plus"; enabled: !App.documentBusy; onClicked: {fileOptions.close();root.finishNameEdit();root.finishTextThen(function(){board.cancelStroke();App.requestNewInCurrentFolder()})} }
                C.MenuAction { objectName: "saveBoardAsButton"; Layout.fillWidth: true; text: qsTranslate("Scalar", "Salvar como"); iconName: "scalar"; enabled: !App.documentBusy; onClicked: {fileOptions.close();root.saveAsRequested()} }
                C.MenuAction {
                    Layout.fillWidth: true; text: qsTranslate("Scalar", "Importar"); iconName: "folder"; enabled: !App.documentBusy
                    C.Icon { anchors.right: parent.right; anchors.rightMargin: 8; anchors.verticalCenter: parent.verticalCenter; width: 12; height: 12; name: "chevron"; color: Theme.text }
                    onClicked: importMenu.open()
                    C.TitleBarMenu {
                        id: importMenu
                        y: parent.height+Theme.xs
                        Action { objectName: "importBoardButton"; text: qsTranslate("Scalar", "Importar quadro"); onTriggered: {fileOptions.close();root.importBoardRequested()} }
                        Action { objectName: "importPdfButton"; text: qsTranslate("Scalar", "Importar PDF"); onTriggered: {fileOptions.close();root.importPdfRequested()} }
                    }
                }
                C.MenuAction { objectName: "exportPdfButton"; Layout.fillWidth: true; text: qsTranslate("Scalar", "Exportar PDF"); iconName: "pdfExport"; enabled: !App.documentBusy && !App.exporting; onClicked: {fileOptions.close();root.exportPdfRequested()} }
                C.MenuAction { visible: root.width<700; Layout.fillWidth: true; text: qsTranslate("Scalar", "Fundo e grade"); iconName: "background"; onClicked: {fileOptions.close();root.toggleContext("background")} }
                C.MenuAction { visible: root.width<800; Layout.fillWidth: true; text: qsTranslate("Scalar", "Navegador"); iconName: "planet"; onClicked: {fileOptions.close();root.toggleBrowser()} }
                }
            }
            C.IconButton {
                objectName: "closeContextOptions"
                anchors.right: parent.right; anchors.rightMargin: Theme.xs; y: Theme.sm
                implicitWidth: 32; implicitHeight: 32; iconName: "close"; label: qsTranslate("Scalar", "Voltar para a ferramenta")
                visible: root.contextMode!=="tool"
                onClicked: root.showToolOptions()
            }
        }

        Rectangle {
            objectName: "headerContextSeparator"
            Layout.alignment: Qt.AlignVCenter
            Layout.minimumWidth: 1; Layout.preferredWidth: 1; Layout.maximumWidth: 1
            Layout.preferredHeight: 24
            color: Theme.selectionBorder
            opacity: .65
        }
        RowLayout {
            id: headerActions
            enabled: !App.constructionPlayback
            objectName: "headerActions"
            Layout.minimumWidth: implicitWidth; Layout.maximumWidth: implicitWidth
            spacing: Theme.sm
        C.ActionButton { implicitHeight: 32; Layout.minimumWidth: implicitWidth; id: fileButton;objectName: "fileMenuButton";text: root.width>=1100 ? qsTranslate("Scalar", "Arquivo") : "";iconName: "folder";enabled: !App.documentBusy;onClicked: root.finishTextThen(function(){board.cancelStroke();root.togglePanel(fileOptions)}) }
        C.IconButton { implicitWidth: 32; implicitHeight: 32; Layout.minimumWidth: implicitWidth; iconName: "minus"; label: qsTranslate("Scalar", "Diminuir zoom"); visible: root.width > Theme.zoomBreakpoint; onClicked: root.zoomTarget.zoomBy(1/1.2) }
        Item {
            id: zoomControl;objectName: "zoomControl"
            visible: root.width>900
            Layout.minimumWidth: 64; Layout.preferredWidth: 64;Layout.preferredHeight: Theme.controlHeight
            property bool editing: false
            function finish() {
                if(!editing)return
                if(zoomInput.acceptableInput)root.zoomTarget.setZoom(Theme.parseDecimal(zoomInput.text)/100)
                editing=false
            }
            Text { anchors.fill: parent;visible: !zoomControl.editing;text: Theme.decimal(Number((root.zoomTarget.zoom*100).toFixed(1)))+"%";color: Theme.secondary;font.pixelSize: Theme.caption;horizontalAlignment: Text.AlignHCenter;verticalAlignment: Text.AlignVCenter }
            MouseArea { objectName: "zoomValueArea";anchors.fill: parent;visible: !zoomControl.editing;cursorShape: Qt.IBeamCursor;onClicked: { zoomInput.text=Theme.decimal(Number((root.zoomTarget.zoom*100).toFixed(2)));zoomControl.editing=true;zoomInput.forceActiveFocus();zoomInput.selectAll() } }
            C.Field {
                id: zoomInput;objectName: "zoomValueInput"
                anchors.fill: parent;visible: zoomControl.editing
                leftPadding: Theme.xs;rightPadding: Theme.xs
                horizontalAlignment: Text.AlignHCenter
                validator: DoubleValidator { bottom: 5;top: 800;decimals: 2;locale: App.localeName;notation: DoubleValidator.StandardNotation }
                Accessible.name: qsTranslate("Scalar", "Zoom em porcentagem, de 5 a 800")
                onAccepted: { zoomControl.finish();board.forceActiveFocus() }
                onActiveFocusChanged: if(!activeFocus)zoomControl.finish()
                Keys.onEscapePressed: { zoomControl.editing=false;board.forceActiveFocus() }
            }
        }
        C.IconButton { implicitWidth: 32; implicitHeight: 32; Layout.minimumWidth: implicitWidth; iconName: "plus"; label: qsTranslate("Scalar", "Aumentar zoom"); visible: root.width > Theme.zoomBreakpoint; onClicked: root.zoomTarget.zoomBy(1.2) }
        C.IconButton { implicitWidth: 32; implicitHeight: 32; Layout.minimumWidth: implicitWidth; iconName: "fit"; label: qsTranslate("Scalar", "Ajustar página"); onClicked: root.zoomTarget.fitPage() }
        C.IconButton { implicitWidth: 32; implicitHeight: 32; Layout.minimumWidth: implicitWidth; objectName: "fullScreenButton";iconName: root.fullScreen ? "restoreScreen" : "fullScreen";label: (root.fullScreen ? qsTranslate("Scalar", "Sair da tela cheia") : qsTranslate("Scalar", "Tela cheia"))+" ("+App.commands.labels.fullscreen+")";selected: root.fullScreen;onClicked: root.fullScreenRequested() }
        C.IconButton { implicitWidth: 32; implicitHeight: 32; Layout.minimumWidth: implicitWidth; id: backgroundButton; visible: root.width>=700;objectName: "backgroundOptionsButton";iconName: "background"; label: qsTranslate("Scalar", "Personalizar fundo e grade da página"); onClicked: root.finishTextThen(function(){board.cancelStroke();root.toggleContext("background")}) }
        C.IconButton { implicitWidth: 32; implicitHeight: 32; Layout.minimumWidth: implicitWidth; objectName: "openBrowserButton"; visible: root.width>=800; iconName: "planet"; label: root.browserOpen ? qsTranslate("Scalar", "Fechar navegador lateral") : qsTranslate("Scalar", "Abrir navegador lateral"); selected: root.browserOpen; onClicked: root.finishTextThen(function(){board.cancelStroke();root.toggleBrowser()}) }
        }
    }
    C.GlassPopover {
        id: shapePicker; objectName: "shapePickerPopup"
        parent: toolbar.shapesButton
        width: 240
        x: Math.min(0,board.width-toolbar.shapesButton.mapToItem(board,0,0).x-width-Theme.sm)
        y: -height-Theme.sm
        contentItem: ColumnLayout {
            spacing: Theme.menuGap
            Repeater {
                model: [{tool:"line",label:qsTranslate("Scalar", "Linha")},{tool:"circle",label:qsTranslate("Scalar", "Círculo")},{tool:"ellipse",label:qsTranslate("Scalar", "Elipse")},{tool:"triangle",label:qsTranslate("Scalar", "Triângulo")},{tool:"rectangle",label:qsTranslate("Scalar", "Retângulo")}]
                C.MenuAction {
                    required property var modelData
                    objectName: "pickShape_"+modelData.tool
                    Layout.fillWidth: true
                    text: modelData.label; iconName: modelData.tool
                    onClicked: {shapePicker.close();board.tool=modelData.tool;root.showToolOptions()}
                }
            }
        }
    }
    C.PageArrangement {
        id: reader
        anchors.fill: board
        canvas: board
        editing: !root.arrangementOpen
        z: 0.75
        visible: App.pageArrangement !== 0 && (root.arrangementOpen || !App.pageInfinite) && !App.constructionPlayback
        vertical: App.pageArrangement === 1
        onPageRequested: index => {
            root.arrangementOpen = false
            board.forceActiveFocus()
        }
    }
    FloatingToolbar {
        id: toolbar
        resizing: dividerDrag.dragging
        z: 1
        width: Math.min(implicitWidth,Math.max(0,board.width-Theme.xxl))
        backdropSource: root.arrangementOpen ? reader : board
        anchors.horizontalCenter: board.horizontalCenter
        anchors.bottom: parent.bottom; anchors.bottomMargin: board.width < toolbar.width+2*navigator.width+Theme.lg*3 ? navigator.height+Theme.lg+Theme.md : Theme.xxl
        hasRecording: root.recorder.count>0
        recording: root.recorder.recording
        recordingEnabled: !App.documentBusy && !root.recorder.exporting && !root.recorder.pending && !App.constructionPlayback || root.recorder.recording
        onRecordingRequested: root.finishTextThen(function(){
            root.editVisiblePage()
            board.cancelStroke()
            if(root.recorder.recording)root.recorder.stop()
            else {
                const center=board.viewportCenter(),scale=board.zoom*96/25.4
                App.startConstructionRecording(Qt.rect(center.x-board.width/(2*scale),center.y-board.height/(2*scale),board.width/scale,board.height/scale))
            }
        })
        geometryMagnet: board.geometryMagnet
        onMagnetToggled: {board.geometryMagnet=!board.geometryMagnet;board.forceActiveFocus()}
        activeTool: root.arrangementOpen ? (reader.handHeld ? "hand" : "") : board.tool
        penColor: board.penColor
        markerColor: board.markerColor
        onToolSelected: tool => root.finishTextThen(function(){
            root.editVisiblePage()
            root.recorder.closePreview()
            board.tool = tool
            root.showToolOptions()
        })
        onPenOptionsRequested: root.showToolOptions()
        onShapeOptionsRequested: root.finishTextThen(function(){root.editVisiblePage();board.cancelStroke();root.recorder.closePreview();root.togglePanel(shapePicker)})
        onEraserOptionsRequested: root.showToolOptions()
        onImageRequested: { root.editVisiblePage(); root.imageRequested() }
        onGeometryOptionsRequested: root.showToolOptions()
    }
    C.ConstructionTimeline {
        id: constructionTimeline
        z: 1
        recorder: root.recorder
        enabled: !App.documentBusy
        anchors.horizontalCenter: board.horizontalCenter
        anchors.bottom: toolbar.top; anchors.bottomMargin: Theme.sm
        width: Math.min(760,board.width-Theme.lg*2)
        onStopRequested: root.finishTextThen(function(){board.cancelStroke();root.recorder.stop()})
        onExportRequested: format => {constructionExport.format=format;constructionExport.open()}
    }
    FileDialog {
        id: constructionExport
        property string format: "mp4"
        title: qsTranslate("Scalar", "Exportar construção")
        fileMode: FileDialog.SaveFile
        defaultSuffix: format
        nameFilters: format==="gif" ? [qsTranslate("Scalar", "Animação GIF (*.gif)")] : [qsTranslate("Scalar", "Vídeo MP4 (*.mp4)")]
        onAccepted: root.recorder.exportAnimation(selectedFile,format)
    }
    C.PageNavigator {
        id: navigator
        z: 1
        objectName: "pageNavigator"
        overviewOpen: pagesPanel.expanded
        arrangementAvailable: App.pageArrangement !== 0
        arrangementOpen: root.arrangementOpen
        displayedPage: root.arrangementOpen ? reader.visiblePage : App.currentPage
        onArrangementRequested: root.finishTextThen(function(){
            board.cancelStroke()
            if (root.arrangementOpen) reader.editPage(reader.visiblePage)
            else root.arrangementOpen = true
        })
        enabled: !App.constructionPlayback
        x: Math.max(Theme.lg,board.width-width-Theme.lg)
        y: root.height-height-Theme.lg
        function moveBy(step) {
            if (root.arrangementOpen) reader.showPage(reader.visiblePage + step)
            else root.finishTextThen(function(){board.cancelStroke();App.selectPage(App.currentPage+step);board.forceActiveFocus()})
        }
        onPreviousRequested: moveBy(-1)
        onNextRequested: moveBy(1)
        onAddRequested: root.finishTextThen(function(){board.cancelStroke();App.addPage();board.forceActiveFocus()})
        onOverviewRequested: root.finishTextThen(function(){board.cancelStroke();root.togglePanel(pagesPanel)})
    }
    C.InlineTextEditor {
        id: inlineText; anchors.fill: board; canvas: board
        onFinished: { const action=root.afterTextEdit;root.afterTextEdit=null;if(action)action() }
    }
    C.ImageCropOverlay { canvas: board; anchors.fill: board; z: .5 }
    PagesPanel {
        id: pagesPanel
        x: Math.max(Theme.lg,Math.min(navigator.x+navigator.width-width,root.width-width-Theme.lg))
        y: Math.max(root.headerHeight+Theme.sm,navigator.y-height-Theme.sm)
        maximumPanelHeight: Math.max(0,navigator.y-root.headerHeight-Theme.sm*2)
        onClosed: board.forceActiveFocus()
    }
    PenOptions { id: penOptions; canvas: board }
    Text { clip: true;
        objectName: "editorStatusText"
        anchors.left: parent.left; anchors.bottom: parent.bottom; anchors.margins: Theme.lg
        width: Math.min(implicitWidth, board.width-Theme.xxl)
        visible: board.tool!=="fragment"
        text: board.drawing ? board.interactionHint : App.status
        color: Theme.secondary; font.pixelSize: Theme.caption; elide: Text.ElideNone
    }
    Shortcut { sequences: App.commands.bindings.eraser; enabled: !App.constructionPlayback && !root.browserFocused && !root.overlaysOpen && !selectionExport.visible && !selectionMenu.visible && !inlineText.active; onActivated: { root.editVisiblePage(); board.tool = "eraser" } }
    readonly property bool penColorShortcutsEnabled: {
        const focus=root.Window.window ? root.Window.window.activeFocusItem : null
        const typing=focus && (focus.hasOwnProperty("textDocument") || focus.hasOwnProperty("acceptableInput"))
        return !typing && !inlineText.active && !projectTitle.editing && !zoomControl.editing && !root.overlaysOpen
            && !App.documentBusy && !board.drawing && !selectionExport.visible && !selectionMenu.visible
            && !pagesPanel.visible && !backgroundOptions.colorDialogOpen && !penOptions.colorDialogOpen && !properties.popupOpen
    }
    Repeater {
        model: 7
        delegate: Item {
            required property int index
            Shortcut { sequences: App.commands.bindings["color"+(index+1)]; context: Qt.ApplicationShortcut; enabled: !App.constructionPlayback && !root.browserFocused && root.penColorShortcutsEnabled; onActivated: penOptions.pickColor(index) }
        }
    }
    readonly property bool eraserSizeShortcutsEnabled: board.tool === "eraser" && board.enabled && !root.overlaysOpen && !selectionExport.visible && !selectionMenu.visible && !inlineText.active && !projectTitle.editing && !zoomControl.editing
    Shortcut { sequences: App.commands.bindings.eraserIncrease; enabled: !App.constructionPlayback && !root.browserFocused && root.eraserSizeShortcutsEnabled; autoRepeat: true; onActivated: board.adjustEraserSize(true) }
    Shortcut { sequences: App.commands.bindings.eraserDecrease; enabled: !App.constructionPlayback && !root.browserFocused && root.eraserSizeShortcutsEnabled; autoRepeat: true; onActivated: board.adjustEraserSize(false) }
    Shortcut { sequences: App.commands.bindings.copy; enabled: !App.constructionPlayback && !root.browserFocused && board.enabled && !projectTitle.editing && !zoomControl.editing && (board.fragmentSelected || board.selectedCount > 0); onActivated: board.copySelection() }
    Shortcut { sequences: App.commands.bindings.cut; enabled: !App.constructionPlayback && !root.browserFocused && board.enabled && !inlineText.active && !projectTitle.editing && !zoomControl.editing && (board.fragmentSelected || board.selectedCount>0); onActivated: board.cutSelection() }
    Shortcut { sequences: App.commands.bindings.paste; enabled: !App.constructionPlayback && !root.browserFocused && !root.overlaysOpen && !selectionExport.visible && !selectionMenu.visible && !inlineText.active && !projectTitle.editing && !zoomControl.editing; onActivated: board.pasteSelection() }
    Shortcut { sequences: App.commands.bindings.select; enabled: !App.constructionPlayback && !root.browserFocused && !root.overlaysOpen && !selectionExport.visible && !selectionMenu.visible && !inlineText.active; onActivated: { root.editVisiblePage(); board.tool = "select" } }
    Shortcut { sequences: App.commands.bindings.delete; enabled: !App.constructionPlayback && !root.browserFocused && !root.overlaysOpen && !selectionExport.visible && !selectionMenu.visible && !inlineText.active && (board.fragmentSelected || board.selectedCount > 0 || board.selectedGuide !== ""); onActivated: board.deleteSelection() }
    Shortcut { sequences: App.commands.bindings.duplicate; enabled: !App.constructionPlayback && !root.browserFocused && !root.overlaysOpen && !selectionExport.visible && !selectionMenu.visible && !inlineText.active && board.selectedCount > 0; onActivated: board.duplicateSelection() }
    Shortcut { sequences: App.commands.bindings.layerUp; enabled: !App.constructionPlayback && !root.browserFocused && !root.overlaysOpen && !selectionExport.visible && !selectionMenu.visible && !inlineText.active && board.selectedCount > 0; onActivated: board.moveSelectionLayer(true) }
    Shortcut { sequences: App.commands.bindings.layerDown; enabled: !App.constructionPlayback && !root.browserFocused && !root.overlaysOpen && !selectionExport.visible && !selectionMenu.visible && !inlineText.active && board.selectedCount > 0; onActivated: board.moveSelectionLayer(false) }
    Shortcut { sequences: App.commands.bindings.text; enabled: !App.constructionPlayback && !root.browserFocused && !root.overlaysOpen && !selectionExport.visible && !selectionMenu.visible && !inlineText.active; onActivated: { root.editVisiblePage(); board.tool = "text" } }
    Shortcut { sequences: App.commands.bindings.pen; enabled: !App.constructionPlayback && !root.browserFocused && !root.overlaysOpen && !selectionExport.visible && !selectionMenu.visible && !inlineText.active; onActivated: { root.editVisiblePage(); board.tool = "pen" } }
    Shortcut { sequences: App.commands.bindings.marker; enabled: !App.constructionPlayback && !root.browserFocused && !root.overlaysOpen && !selectionExport.visible && !selectionMenu.visible && !inlineText.active; onActivated: { root.editVisiblePage(); board.tool = "marker" } }
    Shortcut { sequences: App.commands.bindings.undo; enabled: !App.constructionPlayback && !root.browserFocused && !root.overlaysOpen && !selectionExport.visible && !selectionMenu.visible && !inlineText.active && !board.drawing; onActivated: App.undo() }
    Shortcut { sequences: App.commands.bindings.redo; enabled: !App.constructionPlayback && !root.browserFocused && !root.overlaysOpen && !selectionExport.visible && !selectionMenu.visible && !inlineText.active && !board.drawing; onActivated: App.redo() }
    Shortcut { sequences: App.commands.bindings.save; enabled: !App.constructionPlayback && !root.browserFocused && !root.overlaysOpen && !selectionExport.visible && !selectionMenu.visible; onActivated: root.finishTextThen(function(){App.save()}) }
    Shortcut { sequences: App.commands.bindings.saveAs; enabled: !App.constructionPlayback && !root.browserFocused && !root.overlaysOpen && !selectionExport.visible && !selectionMenu.visible && !inlineText.active; onActivated: root.saveAsRequested() }
    Shortcut { sequences: App.commands.bindings.nextPage; enabled: !App.constructionPlayback && !root.browserFocused && !root.overlaysOpen && !selectionExport.visible && !selectionMenu.visible && !inlineText.active; onActivated: navigator.moveBy(1) }
    Shortcut { sequences: App.commands.bindings.previousPage; enabled: !App.constructionPlayback && !root.browserFocused && !root.overlaysOpen && !selectionExport.visible && !selectionMenu.visible && !inlineText.active; onActivated: navigator.moveBy(-1) }
}
