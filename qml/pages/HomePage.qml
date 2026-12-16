import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import QtQuick.Shapes
import Scalar 1.0
import "../components" as C
import "../theme"
import "../dialogs"
Item {
    id: root
    objectName: "libraryHomePage"
    readonly property bool hasSidebar: width>=Theme.hintBreakpoint
    readonly property bool compactHome: contentArea.width<Theme.mediumBreakpoint || height<Theme.minimumHeight+Theme.section*2
    property string viewMode: "folder"
    readonly property var displayedProjects: { const projects=App.recentProjects; return App.searchProjects(searchField.text,activeFolder,viewMode) }
    property string activeFolder: ""
    property string initialFolder: ""
    readonly property string folderTitle: { const entry=App.folders.find(folder=>folder.id===activeFolder); return entry ? entry.name : qsTranslate("Scalar", "Seus quadros") }
    readonly property string parentFolder: { const entry=App.folders.find(folder=>folder.id===activeFolder); return entry ? entry.parentId : "" }
    readonly property var childFolders: App.folders.filter(folder => folder.parentId===activeFolder)
    signal createRequested()
    signal openRequested()
    signal fullScreenRequested()
    readonly property bool fullScreen: root.Window.window && root.Window.window.visibility===Window.FullScreen
    signal importPdfRequested()
    signal projectRequested(string path, string folderId)
    signal folderProjectCreated(string folderId)
    function enterFolder(folderId) { viewMode="folder"; activeFolder=folderId }
    function openFolderMenu(folderId,x,y) {
        const entry=App.folders.find(folder=>folder.id===folderId)
        if(!entry || App.busy)return
        folderMenu.entry=entry
        folderMenu.x=Math.max(0,Math.min(x,root.width-folderMenu.width))
        folderMenu.y=Math.max(0,Math.min(y,root.height-folderMenu.implicitHeight))
        folderMenu.open()
    }
    function importFolderAt(x,y) {
        function find(item) {
            if(!item.visible)return null
            const p=item.mapFromItem(root,x,y)
            const inside=p.x>=0 && p.y>=0 && p.x<item.width && p.y<item.height
            if(item.clip && !inside)return null
            if(inside && item.importFolderId!==undefined)return item
            for(let i=item.children.length-1;i>=0;--i){const target=find(item.children[i]);if(target)return target}
            return null
        }
        return find(root)
    }
    DeleteProjectDialog { id: deletion }
    FileDialog {
        id: projectExport
        objectName: "libraryExportFileDialog"
        property string projectId: ""
        property bool pdf: false
        title: pdf ? qsTranslate("Scalar", "Exportar quadro como PDF") : qsTranslate("Scalar", "Exportar quadro Scalar")
        fileMode: FileDialog.SaveFile
        defaultSuffix: pdf ? "pdf" : "scalar"
        nameFilters: pdf ? ["PDF (*.pdf)"] : [qsTranslate("Scalar", "Quadro Scalar (*.scalar)")]
        onAccepted: App.exportLibraryProject(projectId,selectedFile,pdf)
    }
    C.GlassPopover {
        id: projectMenu
        objectName: "projectContextMenu"
        property var entry: ({})
        width: 270
        function exportProject(pdf) {
            projectExport.projectId=entry.id;projectExport.pdf=pdf
            projectExport.selectedFile=App.suggestedSaveFile(projectExport.currentFolder,entry.name,pdf ? "pdf" : "scalar")
            close();projectExport.open()
        }
        contentItem: ColumnLayout {
            spacing: Theme.menuGap
            enabled: !App.busy && !App.exporting
            C.MenuAction { objectName: "contextExportProjectPdfButton"; text: qsTranslate("Scalar", "Exportar como PDF"); iconName: "pdfExport"; Layout.fillWidth: true; onClicked: projectMenu.exportProject(true) }
            C.MenuAction { objectName: "contextExportProjectScalarButton"; text: qsTranslate("Scalar", "Exportar quadro Scalar"); iconName: "scalar"; Layout.fillWidth: true; onClicked: projectMenu.exportProject(false) }
            C.MenuAction { objectName: "contextDuplicateProjectButton"; text: qsTranslate("Scalar", "Duplicar quadro"); iconName: "duplicate"; Layout.fillWidth: true; onClicked: { const id=projectMenu.entry.id;projectMenu.close();App.duplicateProject(id) } }
            C.MenuAction { objectName: "contextDeleteProjectButton"; text: qsTranslate("Scalar", "Excluir quadro"); iconName: "trash"; Layout.fillWidth: true; onClicked: { const entry=projectMenu.entry;projectMenu.close();deletion.ask(entry,false) } }
        }
    }
    EditProjectDialog { id: projectEditor }
    FolderDialog { id: folderDialog }
    C.GlassPopover {
        id: folderMenu
        objectName: "folderContextMenu"
        property var entry: ({})
        width: 240
        contentItem: ColumnLayout {
            spacing: Theme.menuGap
            enabled: !App.busy
            C.MenuAction { objectName: "contextEditFolderButton"; text: qsTranslate("Scalar", "Editar pasta"); iconName: "pen"; Layout.fillWidth: true; onClicked: { const entry=folderMenu.entry;folderMenu.close();folderDialog.edit(entry) } }
            C.MenuAction { objectName: "contextDeleteFolderButton"; text: qsTranslate("Scalar", "Excluir pasta"); iconName: "trash"; Layout.fillWidth: true; onClicked: { const entry=folderMenu.entry;folderMenu.close();folderDeletion.ask(entry) } }
        }
    }
    DeleteFolderDialog { id: folderDeletion; onDeletionConfirmed: (folderId,parentId) => { if(App.deleteFolder(folderId) && !App.folders.some(folder => folder.id===root.activeFolder))root.activeFolder=parentId } }
    Component.onCompleted: {
        if(initialFolder!=="" && App.folders.some(folder => folder.id===initialFolder)) activeFolder=initialFolder
    }
    C.LibrarySidebar {
        id: sidebar; width: Theme.librarySidebarWidth; height: parent.height; visible: root.hasSidebar
        activeFolder: root.activeFolder; viewMode: root.viewMode
        onFolderRequested: folderId => { root.activeFolder=folderId; root.viewMode="folder"; searchField.text="" }
        onSectionRequested: mode => { root.activeFolder=""; root.viewMode=mode; searchField.text="" }
        onFolderContextRequested: (folderId,x,y) => { const point=sidebar.mapToItem(root,x,y);root.openFolderMenu(folderId,point.x,point.y) }
    }
    Item {
    id: contentArea
    anchors.top: parent.top; anchors.bottom: parent.bottom; anchors.right: parent.right
    anchors.left: root.hasSidebar ? sidebar.right : parent.left
    Loader {
        anchors.fill: parent
        active: ["settings","trash","backup"].includes(root.viewMode)
        sourceComponent: root.viewMode === "backup" ? backupScreen : root.viewMode === "trash" ? trashScreen : settingsScreen
    }
    Component { id: settingsScreen; SettingsPage { showBackButton: !root.hasSidebar; onBackRequested: root.viewMode="folder" } }
    Component { id: backupScreen; BackupPage { showBackButton: !root.hasSidebar; onBackRequested: root.viewMode="folder" } }
    Component { id: trashScreen; TrashPage { showBackButton: !root.hasSidebar; onBackRequested: root.viewMode="folder"; onPermanentDeletionRequested: entry => deletion.ask(entry,true) } }
    C.PageLayout {
        objectName: "libraryPageLayout"
        visible: !["settings","trash","backup"].includes(root.viewMode)
        Item {
            objectName: "libraryPageHeader"
            Layout.fillWidth: true
            implicitHeight: Theme.touch
            RowLayout {
                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
                spacing: Theme.controlGap
                ApplicationLogo { objectName: "applicationLogo"; visible: !root.hasSidebar; Layout.preferredWidth: Theme.touch; Layout.preferredHeight: Theme.touch }
                Text { text: root.hasSidebar ? qsTranslate("Scalar", "Sua biblioteca") : "Scalar"; color: Theme.text; font.pixelSize: Theme.heading; font.weight: Font.DemiBold }
            }
            RowLayout {
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                spacing: Theme.groupGap
                C.Field {
                    id: searchField; objectName: "boardSearchField"
                    Layout.preferredWidth: Math.min(360,contentArea.width-(root.hasSidebar?380:360))
                    placeholderText: qsTranslate("Scalar", "Buscar quadros"); leftPadding: Theme.icon+Theme.xl; rightPadding: Theme.touch
                    C.Icon { name: "search"; color: Theme.secondary; anchors.left: parent.left; anchors.leftMargin: Theme.md; anchors.verticalCenter: parent.verticalCenter }
                    C.IconButton { anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter; iconName: "close"; visible: searchField.text!==""; label: qsTranslate("Scalar", "Limpar busca"); onClicked: searchField.clear() }
                }
                C.ActionButton { visible: !root.hasSidebar; iconName: "trash"; text: qsTranslate("Scalar", "Lixeira"); onClicked: { root.activeFolder="";root.viewMode="trash" } }
                C.IconButton { objectName: "homeFullScreenButton";iconName: root.fullScreen ? "restoreScreen" : "fullScreen";label: (root.fullScreen ? qsTranslate("Scalar", "Sair da tela cheia") : qsTranslate("Scalar", "Tela cheia"))+" ("+App.commands.labels.fullscreen+")";selected: root.fullScreen;onClicked: root.fullScreenRequested() }
                C.ActionButton { visible: !root.hasSidebar; text: qsTranslate("Scalar", "Configurações"); onClicked: { root.activeFolder=""; root.viewMode="settings" } }
                C.IconButton { visible: !root.hasSidebar; label: "Backup"; iconName: "save"; onClicked: {root.activeFolder="";root.viewMode="backup"} }
            }
        }
        Rectangle {
            id: heroPanel
            readonly property real contentPadding: root.compactHome ? Theme.lg : Theme.xl
            readonly property color accentInk: Theme.dark ? "#58b9d5" : Theme.accent
            visible: root.activeFolder==="" && root.viewMode==="folder" && searchField.text==="" && (App.folders.length===0 || root.height>=Theme.windowHeight+Theme.section*2)
            implicitHeight: Math.max(root.compactHome ? Theme.homeHeroCompactHeight : Theme.homeHeroMediumHeight, heroCopy.implicitHeight + contentPadding*2)
            Layout.fillWidth: true; Layout.preferredHeight: implicitHeight; Layout.minimumHeight: implicitHeight
            radius: Theme.radiusLarge
            border.color: Theme.border
            gradient: Gradient {
                orientation: Gradient.Horizontal
                GradientStop { position: 0; color: Theme.surface }
                GradientStop { position: 1; color: Theme.dark ? "#171f23" : "#eaf4f7" }
            }
            Shape {
                id: heroWave
                anchors.fill: parent
                visible: heroIllustration.visible
                ShapePath {
                    strokeWidth: 0
                    strokeColor: "transparent"
                    fillGradient: LinearGradient {
                        x1: heroWave.width * .4; y1: heroWave.height
                        x2: heroWave.width * .88; y2: heroWave.height * .25
                        GradientStop { position: 0; color: Theme.dark ? "#1d3038" : "#d7eaf0" }
                        GradientStop { position: 1; color: "transparent" }
                    }
                    startX: heroWave.width * .39; startY: heroWave.height - 1
                    PathCubic {
                        control1X: heroWave.width * .58; control1Y: heroWave.height * .83
                        control2X: heroWave.width * .57; control2Y: heroWave.height * .15
                        x: heroWave.width * .9; y: heroWave.height * .29
                    }
                    PathLine { x: heroWave.width * .96; y: heroWave.height - 1 }
                    PathLine { x: heroWave.width * .39; y: heroWave.height - 1 }
                }
            }
            RowLayout {
                anchors.fill: parent; anchors.margins: heroPanel.contentPadding; spacing: Theme.xxl
                ColumnLayout {
                    id: heroCopy
                    Layout.fillWidth: true; Layout.alignment: Qt.AlignVCenter; spacing: Theme.controlGap
                    Text { visible: !root.compactHome; text: qsTranslate("Scalar", "ESCREVER · DESENHAR · EXPLORAR"); color: Theme.secondary; font.pixelSize: Theme.caption; font.letterSpacing: 1.5 }
                    Text {
                        Layout.fillWidth: true
                        text: qsTranslate("Scalar", "Dê espaço às<br>suas próximas <font color=\"%1\">ideias.</font>").arg(heroPanel.accentInk)
                        textFormat: Text.StyledText
                        color: Theme.text
                        font.pixelSize: root.compactHome ? Theme.heading : root.height<Theme.windowHeight+Theme.section*2 ? Theme.heading+8 : Theme.title
                        font.weight: Font.DemiBold
                        wrapMode: Text.WordWrap
                    }
                    Text { Layout.fillWidth: true; text: qsTranslate("Scalar", "Um quadro para anotar, desenhar e organizar o que você imagina."); color: Theme.secondary; font.pixelSize: Theme.body; wrapMode: Text.WordWrap }
                    C.ActionButton { objectName: "newProjectButton"; text: qsTranslate("Scalar", "Criar novo quadro"); iconName: "pen"; centerIconWithText: true; primary: true; onClicked: root.createRequested() }
                }
                Item {
                    id: heroIllustration
                    Layout.preferredWidth: Math.min(320, heroPanel.width * .34)
                    Layout.preferredHeight: Math.min(168, heroPanel.height - 2 * heroPanel.contentPadding)
                    Layout.alignment: Qt.AlignVCenter
                    visible: heroPanel.width >= 640
                    Rectangle {
                        width: parent.width * .79; height: parent.height * .78
                        anchors.right: parent.right; anchors.rightMargin: Theme.md
                        anchors.verticalCenter: parent.verticalCenter; anchors.verticalCenterOffset: Theme.lg
                        radius: Theme.radiusLarge; rotation: 7
                        color: Theme.dark ? "#213139" : "#d5e7ec"
                        border.color: Theme.dark ? "#30434a" : "#c1d7de"
                    }
                    Rectangle {
                        width: parent.width * .82; height: parent.height * .88
                        anchors.right: parent.right; anchors.rightMargin: Theme.xxl
                        anchors.verticalCenter: parent.verticalCenter; anchors.verticalCenterOffset: -Theme.xs
                        radius: Theme.radiusLarge; rotation: -4
                        border.color: Theme.dark ? "#435256" : "#abc3cb"
                        gradient: Gradient {
                            GradientStop { position: 0; color: Theme.dark ? "#293236" : Theme.surface }
                            GradientStop { position: 1; color: Theme.dark ? "#1c2529" : "#edf5f7" }
                        }
                        Shape {
                            id: heroArt
                            anchors.fill: parent
                            ShapePath { strokeColor: Theme.secondary; strokeWidth: 1.5; fillColor: "transparent"; PathAngleArc { centerX: heroArt.width*.31; centerY: heroArt.height*.47; radiusX: Math.min(heroArt.width*.16, heroArt.height*.24); radiusY: radiusX; startAngle: 0; sweepAngle: 360 } }
                            ShapePath { strokeColor: heroPanel.accentInk; strokeWidth: 1.5; fillColor: Theme.accentSoft; startX: heroArt.width*.69; startY: heroArt.height*.19; PathLine { x: heroArt.width*.87; y: heroArt.height*.72 } PathLine { x: heroArt.width*.51; y: heroArt.height*.72 } PathLine { x: heroArt.width*.69; y: heroArt.height*.19 } }
                        }
                    }
                    Rectangle {
                        anchors.left: parent.left; anchors.bottom: parent.bottom
                        width: artLabel.implicitWidth + Theme.md * 2; height: 34
                        radius: Theme.radiusMedium
                        color: Theme.surface
                        border.color: Theme.dark ? "#435256" : "#c1d7de"
                        RowLayout {
                            id: artLabel
                            anchors.centerIn: parent; spacing: Theme.sm
                            C.Icon { name: "shapes"; Layout.preferredWidth: 16; Layout.preferredHeight: 16; color: heroPanel.accentInk }
                            Text { text: qsTranslate("Scalar", "Ideias tomam forma."); color: Theme.text; font.pixelSize: Theme.caption }
                        }
                    }
                }
            }
        }
        RowLayout {
            Layout.fillWidth: true; spacing: Theme.controlGap
            visible: root.activeFolder==="" && root.viewMode==="folder" && searchField.text==="" && (!root.compactHome || App.folders.length===0)
            Repeater {
                model: [{icon:"pen",iconColor:Theme.folderColors[0],title:qsTranslate("Scalar", "Começar agora"),detail:qsTranslate("Scalar", "Um quadro com seu padrão"),action:"quick"},{icon:"folder",iconColor:Theme.folderColors[1],title:qsTranslate("Scalar", "Importar quadro"),detail:qsTranslate("Scalar", "Abra um arquivo .scalar"),action:"open"},{icon:"page",iconColor:Theme.folderColors[3],title:qsTranslate("Scalar", "Importar PDF"),detail:qsTranslate("Scalar", "Anote sobre suas páginas"),action:"pdf"}]
                AbstractButton {
                    required property var modelData
                    implicitHeight: Math.max(root.height<Theme.windowHeight+Theme.section*2 ? Theme.touch+Theme.lg : Theme.homeActionHeight, implicitContentHeight + topPadding + bottomPadding)
                    Layout.fillWidth: true; Layout.preferredHeight: implicitHeight; Layout.minimumHeight: implicitHeight
                    hoverEnabled: true; enabled: !App.busy
                    Accessible.name: modelData.title
                    background: Rectangle { radius: Theme.radiusLarge; color: parent.hovered ? Theme.hover : Theme.surface; border.color: Theme.border }
                    contentItem: RowLayout {
                        spacing: Theme.groupGap
                        C.Icon {
                            Layout.preferredWidth: Theme.xl; Layout.preferredHeight: Theme.xl
                            Layout.alignment: Qt.AlignVCenter
                            name: modelData.icon; color: modelData.iconColor
                            visible: root.width > Theme.compactBreakpoint
                        }
                        ColumnLayout {
                            Layout.fillWidth: true; spacing: Theme.xs
                            Text { Layout.fillWidth: true; text: modelData.title; wrapMode: Text.WordWrap; color: Theme.text; font.pixelSize: Theme.body; font.weight: Font.DemiBold }
                            Text { Layout.fillWidth: true; visible: root.width > Theme.compactBreakpoint; text: modelData.detail; wrapMode: Text.WordWrap; color: Theme.secondary; font.pixelSize: Theme.caption }
                        }
                    }
                    padding: Theme.lg
                    onClicked: { if(modelData.action==="quick") App.newDefault(); else if(modelData.action==="open") root.openRequested(); else root.importPdfRequested() }
                }
            }
        }
        GridLayout {
            Layout.fillWidth: true
            columns: contentArea.width < Theme.mediumBreakpoint ? 1 : 2
            columnSpacing: Theme.groupGap
            rowSpacing: Theme.controlGap
            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.groupGap
            C.IconButton {
                objectName: "backToProjectsButton"
                visible: root.activeFolder!==""; iconName: "back"
                label: root.parentFolder ? qsTranslate("Scalar", "Voltar para a pasta anterior") : qsTranslate("Scalar", "Voltar aos seus quadros")
                onClicked: root.activeFolder=root.parentFolder
                DropArea {
                    anchors.fill: parent; keys: ["scalar-project"]
                    onDropped: event => {
                        if(!event.source || !event.source.projectId)return
                        const project=event.source.projectId
                        event.accept()
                        Qt.callLater(function(){ if(App.moveProjectToFolder(project,root.parentFolder))root.activeFolder=root.parentFolder })
                    }
                }
            }
            Text { clip: true; Layout.minimumWidth: 0; Layout.fillWidth: true; text: searchField.text ? qsTranslate("Scalar", "Resultados da busca") : root.viewMode==="recent" ? qsTranslate("Scalar", "Quadros recentes") : root.viewMode==="all" ? qsTranslate("Scalar", "Todos os quadros") : root.folderTitle; elide: Text.ElideNone; color: Theme.text; font.pixelSize: Theme.heading; font.weight: Font.DemiBold }
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                spacing: Theme.controlGap
            C.ActionButton {
                objectName: "newProjectInFolderButton"
                visible: root.activeFolder!==""
                text: qsTranslate("Scalar", "Novo quadro")
                iconName: "pen"
                primary: true
                onClicked: { root.folderProjectCreated(root.activeFolder); App.newDefaultInFolder(root.activeFolder) }
            }
            C.ActionButton { objectName: "newFolderButton"; text: qsTranslate("Scalar", "Nova pasta"); iconName: "folder"; onClicked: folderDialog.create(root.activeFolder) }
            }
        }
        Flickable {
            Layout.fillWidth: true; Layout.preferredHeight: Theme.folderCardHeight
            visible: root.childFolders.length>0 && root.viewMode==="folder" && searchField.text===""; clip: true
            contentWidth: foldersRow.implicitWidth; contentHeight: height
            boundsBehavior: Flickable.StopAtBounds
            Row {
                id: foldersRow; spacing: Theme.controlGap
                Repeater {
                    model: root.childFolders
                    C.FolderCard {
                        required property var modelData
                        folderId: modelData.id; folderName: modelData.name; folderColor: modelData.color; projectCount: modelData.count
                        onClicked: root.enterFolder(folderId)
                        onEditRequested: folderDialog.edit(modelData)
                        onContextRequested: (x,y) => { const point=mapToItem(root,x,y);root.openFolderMenu(folderId,point.x,point.y) }
                    }
                }
            }
        }
        GridView {
            id: grid
            objectName: "libraryProjectGrid"
            readonly property real tileHeight: Math.min(Theme.cardHeight,Math.max(Theme.colorPlaneHeight,height))
            Layout.fillWidth: true; Layout.fillHeight: true; clip: true
            Layout.rightMargin: -Theme.lg
            boundsBehavior: Flickable.StopAtBounds
            boundsMovement: Flickable.StopAtBounds
            flickableDirection: Flickable.VerticalFlick
            pixelAligned: true
            activeFocusOnTab: true
            cellWidth: width/Math.max(1,Math.floor(width/Theme.cardWidth))
            cellHeight: tileHeight+Theme.lg
            model: root.displayedProjects
            delegate: C.ProjectCard {
                required property var modelData
                width: grid.cellWidth-Theme.lg
                height: grid.tileHeight
                projectName: modelData.name
                projectId: modelData.id
                projectPath: modelData.fileAvailable ? modelData.path : ""
                updated: modelData.updated
                thumbnail: modelData.thumbnail
                onClicked: root.projectRequested(modelData.path,modelData.folderId)
                onEditRequested: projectEditor.edit(modelData)
                onContextRequested: (x,y) => {
                    if(App.busy || App.exporting)return
                    projectMenu.entry=modelData
                    const point=mapToItem(root,x,y)
                    projectMenu.x=Math.max(0,Math.min(point.x,root.width-projectMenu.width))
                    projectMenu.y=Math.max(0,Math.min(point.y,root.height-projectMenu.implicitHeight))
                    projectMenu.open()
                }
            }
            ScrollBar.vertical: C.OverlayScrollBar {
                objectName: "libraryProjectScrollBar"
                x: grid.width-Theme.lg-width
                y: 0; height: grid.height
            }
            ColumnLayout {
                anchors.centerIn: parent
                width: Math.max(0,Math.min(420,grid.width-Theme.xxl))
                spacing: Theme.groupGap
                visible: grid.count === 0
                C.EmptyLibraryArt {
                    Layout.alignment: Qt.AlignHCenter
                    Layout.preferredWidth: Math.min(300,parent.width)
                    Layout.preferredHeight: Math.min(180,Math.max(72,grid.height-100))
                    searching: searchField.text!==""
                    visible: grid.height>=160
                }
                Text { Layout.fillWidth: true; text: searchField.text ? qsTranslate("Scalar", "Nenhum quadro encontrado") : App.folders.length && !root.activeFolder && root.viewMode==="folder" ? qsTranslate("Scalar", "Cada ideia no seu lugar") : qsTranslate("Scalar", "Espaço para suas próximas ideias"); color: Theme.text; font.pixelSize: Theme.lg; font.weight: Font.DemiBold; horizontalAlignment: Text.AlignHCenter; wrapMode: Text.WordWrap }
                Text { text: searchField.text ? qsTranslate("Scalar", "Tente buscar por outro nome.") : root.activeFolder ? qsTranslate("Scalar", "Crie um quadro ou arraste um para esta pasta.") : root.viewMode!=="folder" ? qsTranslate("Scalar", "Seus quadros aparecerão aqui.") : App.folders.length ? qsTranslate("Scalar", "Seus quadros estão nas pastas acima.") : qsTranslate("Scalar", "Seu primeiro quadro está esperando."); color: Theme.secondary; font.pixelSize: Theme.body; Layout.fillWidth: true; horizontalAlignment: Text.AlignHCenter; wrapMode: Text.WordWrap }
            }
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.controlGap
            Text { clip: true; Layout.minimumWidth: 0; Layout.fillWidth: true; text: App.status; color: Theme.secondary; font.pixelSize: Theme.caption; elide: Text.ElideNone }
            Text { objectName: "libraryProjectCount"; text: root.displayedProjects.length + (root.displayedProjects.length===1 ? qsTranslate("Scalar", " quadro") : qsTranslate("Scalar", " quadros")); color: Theme.secondary; font.pixelSize: Theme.caption }
        }
    }
    }
}
