import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import Scalar 1.0
import "pages"
import "dialogs"
import "components" as C
import "theme"
ApplicationWindow {
    id: window
    property string homeFolder: ""
    property bool wasMaximized: false
    property bool shutdownApproved: false
    readonly property bool roundedFrame: windowFrame.cornerRadius > 0 && visibility === Window.Windowed
    function toggleFullScreen() {
        if(visibility===Window.FullScreen){if(wasMaximized)showMaximized();else showNormal()}
        else {wasMaximized=visibility===Window.Maximized;windowFrame.prepareFullScreen();showFullScreen()}
    }
    width: Theme.windowWidth; height: Theme.windowHeight
    minimumWidth: Theme.minimumWidth; minimumHeight: Theme.minimumHeight
    flags: Qt.Window | (windowFrame.clientDecorated ? Qt.FramelessWindowHint : 0)
    visible: true
    title: "Scalar"
    NativeWindowFrame {
        id: windowFrame; objectName: "nativeWindowFrame"; window: window; titleBar: applicationMenu
        backgroundColor: App.active ? Theme.workspace : Theme.background
        surfaceColor: Theme.surface; borderColor: Theme.border
        sidebarWidth: !App.active && window.width>=Theme.hintBreakpoint ? Theme.librarySidebarWidth : 0
    }
    menuBar: MenuBar {
        id: applicationMenu
        objectName: "applicationMenuBar"
        visible: !windowFrame.integrated || window.visibility!==Window.FullScreen
        implicitHeight: windowFrame.integrated ? windowFrame.captionHeight : 32
        leftPadding: windowFrame.integrated ? 36 : 0
        rightPadding: windowFrame.integrated ? windowFrame.captionButtonsWidth : 0
        topPadding: 0; bottomPadding: 0
        font.pixelSize: Theme.body
        delegate: MenuBarItem {
            id: menuLabel
            implicitHeight: windowFrame.integrated ? windowFrame.captionHeight : 32
            topPadding: 0; bottomPadding: 0
            leftPadding: Theme.sm; rightPadding: Theme.sm
            font.pixelSize: Theme.body
            contentItem: Text { text: menuLabel.text.replace(/&/g,""); font: menuLabel.font; color: Theme.text; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
            background: Rectangle {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                height: Math.min(parent.height,22)
                radius: Theme.xs
                color: menuLabel.down ? Theme.pressed : menuLabel.highlighted || menuLabel.hovered ? Theme.hover : "transparent"
            }
        }
        palette.buttonText: Theme.text
        palette.windowText: Theme.text
        palette.text: Theme.text
        palette.base: Theme.surface
        palette.window: Theme.surface
        palette.highlight: Theme.hover
        palette.highlightedText: Theme.text
        background: Rectangle {
            color: Theme.surface
            border.color: Theme.border
            // Windows supplies the outer frame; rounded Linux windows draw it separately.
            border.width: window.roundedFrame || (windowFrame.integrated && !windowFrame.clientDecorated) ? 0 : 1
            Rectangle {
                visible: parent.border.width === 0
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: 1
                color: Theme.border
            }
            ApplicationLogo { objectName: "captionLogo"; visible: windowFrame.integrated; width: 16; height: 16; x: 10; anchors.verticalCenter: parent.verticalCenter }
            Item {
                objectName: "captionDragArea"
                visible: windowFrame.clientDecorated
                x: applicationMenu.leftPadding + applicationMenu.contentWidth
                width: Math.max(0, parent.width - x - windowFrame.captionButtonsWidth)
                height: parent.height
                DragHandler {
                    target: null
                    onActiveChanged: if (active) window.startSystemMove()
                }
                TapHandler { onDoubleTapped: windowFrame.toggleMaximize() }
            }
            C.CaptionButtons { visible: windowFrame.integrated; anchors.right: parent.right; height: parent.height; frame: windowFrame; targetWindow: window }
        }
        C.TitleBarMenu {
            title: "&Ver"
            objectName: "viewTitleBarMenu"
            Component.onCompleted: windowFrame.useThemedMenu(this)
            Action { property string commandId: "fullscreen"; objectName: "viewFullScreenAction"; text: window.visibility===Window.FullScreen ? "Sair da tela cheia" : "Tela cheia"; checkable: true; checked: window.visibility===Window.FullScreen; onTriggered: window.toggleFullScreen() }
        }
        C.TitleBarMenu {
            title: "&Sobre"
            objectName: "aboutTitleBarMenu"
            Component.onCompleted: windowFrame.useThemedMenu(this)
            Action { property string commandId: ""; objectName: "developerProfileAction"; text: "Desenvolvedor"; onTriggered: Qt.openUrlExternally("https://github.com/jefersonapps") }
            Action { property string commandId: "commands"; objectName: "commandPaletteAction"; text: "Paleta de comandos"; onTriggered: commandPalette.open() }
            Action { property string commandId: ""; objectName: "contributeAction"; text: "Contribuir com o projeto"; onTriggered: contribution.open() }
        }
    }
    Rectangle {
        parent: window.contentItem.parent
        anchors.fill: parent
        // Keep the antialiased stroke inside the native window mask.
        anchors.margins: 1
        z: 1
        visible: window.roundedFrame
        radius: Math.max(0, windowFrame.cornerRadius - anchors.margins)
        antialiasing: true
        color: "transparent"
        border.color: Theme.border
    }
    C.WindowResizeHandles {
        parent: window.contentItem.parent
        anchors.fill: parent
        z: 1
        visible: windowFrame.clientDecorated && window.visibility === Window.Windowed
        targetWindow: window
    }
    color: Theme.background
    onClosing: close => {
        close.accepted=window.shutdownApproved
        if(window.shutdownApproved || App.leaving)return
        if(App.active && pageLoader.item && !pageLoader.item.prepareToClose())return
        App.requestShutdown()
    }
    Connections {
        target: App
        function onShutdownReady() { window.shutdownApproved=true; Qt.callLater(function(){window.close()}) }
    }
    Loader {
        id: pageLoader
        anchors.fill: parent
        enabled: !App.leaving
        sourceComponent: App.active ? editor : home
    }
    Component {
        id: home
        HomePage {
            initialFolder: window.homeFolder
            onCreateRequested: { window.homeFolder=""; newProject.open() }
            onProjectRequested: (path,folderId) => { window.homeFolder=folderId; App.openPath(path) }
            onFolderProjectCreated: folderId => window.homeFolder=folderId
            onOpenRequested: { window.homeFolder=""; openFile.open() }
            onImportPdfRequested: pdfFile.open()
            onFullScreenRequested: window.toggleFullScreen()
        }
    }
    DropArea {
        id: projectDrop
        objectName: "projectImportDropArea"
        parent: Overlay.overlay
        anchors.fill: parent
        z: 10000
        // A drop target above a modal popup makes Qt Quick block wheel delivery.
        enabled: !App.leaving && !App.loading && !commandPalette.visible
        property Item targetFolder: null
        function clearTarget() {
            if(targetFolder)targetFolder.importDropActive=false
            targetFolder=null
        }
        function updateTarget(event) {
            const point=pageLoader.item ? mapToItem(pageLoader.item,event.x,event.y) : Qt.point(0,0)
            const target=!App.active && pageLoader.item ? pageLoader.item.importFolderAt(point.x,point.y) : null
            if(target===targetFolder)return
            clearTarget();targetFolder=target
            if(targetFolder)targetFolder.importDropActive=true
        }
        onEntered: drag => {
            drag.accepted=drag.hasUrls && drag.urls.length===1 && App.canImportProject(drag.urls[0])
            if(drag.accepted){drag.accept(Qt.CopyAction);updateTarget(drag)}
        }
        onPositionChanged: drag => updateTarget(drag)
        onExited: clearTarget()
        onEnabledChanged: if(!enabled)clearTarget()
        onDropped: drop => {
            if(!drop.hasUrls || drop.urls.length!==1 || !App.canImportProject(drop.urls[0]))return
            updateTarget(drop)
            const url=drop.urls[0]
            const folder=targetFolder ? targetFolder.importFolderId : pageLoader.item && !App.active ? pageLoader.item.activeFolder : ""
            clearTarget()
            drop.accept(Qt.CopyAction)
            if(App.active && pageLoader.item)pageLoader.item.importDroppedProject(url)
            else {
                window.homeFolder=pageLoader.item ? pageLoader.item.activeFolder : ""
                App.requestImportProject(url,folder)
            }
        }
    }
    Component {
        id: editor
        EditorPage { overlaysOpen: App.leaving || contribution.visible || commandPalette.visible || settings.visible || saveFile.visible || openFile.visible || imageFile.visible || pdfFile.visible || exportFile.visible || pdfImport.visible || newProject.visible || recovery.visible; onBackRequested: App.requestHome(); onSaveAsRequested: saveFile.open(); onImportBoardRequested: openFile.open(); onImageRequested: imageFile.open(); onImportPdfRequested: pdfFile.open(); onExportPdfRequested: exportFile.openForProject(); onFullScreenRequested: window.toggleFullScreen() }
    }
    NewProjectDialog { id: newProject }
    SettingsDialog { id: settings }
    CommandPaletteDialog { id: commandPalette }
    ContributionDialog { id: contribution }
    ImportPdfDialog { id: pdfImport }
    FileDialog { id: pdfFile; title: "Importar PDF"; nameFilters: ["PDF (*.pdf)"]; onAccepted: App.inspectPdfFile(selectedFile) }
    FileDialog { id: openFile; objectName: "importBoardFileDialog"; title: "Importar quadro"; nameFilters: ["Quadros Scalar (*.scalar *.board *.zip)"]; onAccepted: { window.homeFolder=""; App.open(selectedFile) } }
    FileDialog { id: saveFile; objectName: "saveBoardFileDialog"; title: "Salvar quadro completo como"; fileMode: FileDialog.SaveFile; defaultSuffix: "scalar"; nameFilters: ["Quadro Scalar (*.scalar)"]; onAccepted: App.saveAs(selectedFile) }
    FileDialog {
        id: exportFile; objectName: "exportPdfFileDialog"
        title: "Exportar todas as páginas como PDF"
        fileMode: FileDialog.SaveFile; defaultSuffix: "pdf"; nameFilters: ["PDF (*.pdf)"]
        function openForProject() { selectedFile=App.suggestedPdfExportFile(currentFolder);open() }
        onAccepted: App.exportPdf(selectedFile)
    }
    FileDialog { id: imageFile; title: "Importar imagens"; fileMode: FileDialog.OpenFiles; nameFilters: ["Imagens (*.png *.jpg *.jpeg *.webp *.bmp *.svg)"]; onAccepted: { if(pageLoader.item) pageLoader.item.insertImages(selectedFiles) } }
    C.ModernDialog {
        id: savingDialog
        objectName: "savingBeforeLeavingDialog"
        visible: App.leaving
        closePolicy: Popup.NoAutoClose
        contentItem: ColumnLayout {
            spacing: Theme.lg
            BusyIndicator { objectName: "savingBeforeLeavingSpinner"; Layout.alignment: Qt.AlignHCenter; running: App.leaving && App.leaveError===""; visible: running }
            Text { Layout.fillWidth: true; text: App.leaveError ? "Não foi possível salvar" : "Salvando…"; color: Theme.text; font.pixelSize: Theme.heading; font.weight: Font.DemiBold; horizontalAlignment: Text.AlignHCenter }
            Text { Layout.fillWidth: true; text: App.leaveError || "Aguarde enquanto suas alterações são salvas."; color: Theme.secondary; font.pixelSize: Theme.body; wrapMode: Text.WordWrap; horizontalAlignment: Text.AlignHCenter }
            C.ActionButton { objectName: "retryLeavingSaveButton"; visible: App.leaveError!==""; Layout.fillWidth: true; text: "Tentar novamente"; primary: true; onClicked: App.retryLeaving() }
            C.ActionButton { objectName: "cancelLeavingSaveButton"; visible: App.leaveError!==""; Layout.fillWidth: true; text: "Continuar editando"; onClicked: App.cancelLeaving() }
        }
    }
    C.ModernDialog {
        id: recovery
        closePolicy: Popup.NoAutoClose
        contentItem: ColumnLayout {
            spacing: Theme.lg
            Text { text: "Suas ideias continuam aqui"; color: Theme.text; font.pixelSize: Theme.heading; font.weight: Font.DemiBold; Layout.fillWidth: true; wrapMode: Text.WordWrap }
            Text { text: "Encontramos alterações de uma sessão não finalizada. Deseja recuperar o último quadro?"; color: Theme.secondary; font.pixelSize: Theme.body; Layout.fillWidth: true; wrapMode: Text.WordWrap }
            C.ActionButton { text: "Recuperar quadro"; primary: true; Layout.fillWidth: true; onClicked: { App.recover(); recovery.close() } }
            C.ActionButton { text: "Descartar recuperação"; Layout.fillWidth: true; onClicked: { App.discardRecovery(); recovery.close() } }
        }
    }
    Component.onCompleted: {
        App.detectToolbarBlurSupport(window)
        if(App.recoveryAvailable) recovery.open()
    }
    Shortcut { sequences: App.commands.bindings.open; enabled: !contribution.visible && !commandPalette.visible && !(App.active && pageLoader.item && pageLoader.item.browserFocused) && !App.leaving && !settings.visible && !newProject.visible && !recovery.visible; onActivated: openFile.open() }
    Shortcut { sequences: App.commands.bindings.new; enabled: !contribution.visible && !commandPalette.visible && !(App.active && pageLoader.item && pageLoader.item.browserFocused) && !App.leaving && !settings.visible && !newProject.visible && !recovery.visible; onActivated: newProject.open() }
    Shortcut { sequences: App.commands.bindings.fullscreen; enabled: !commandPalette.visible; onActivated: window.toggleFullScreen() }
    Shortcut { sequences: App.commands.bindings.commands; enabled: !contribution.visible && !commandPalette.visible && !App.leaving && !recovery.visible; onActivated: commandPalette.open() }
}
