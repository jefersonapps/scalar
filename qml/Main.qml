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
    readonly property int progressDialogDelay: 500
    property bool slowManualSave: false
    Timer { interval: window.progressDialogDelay; running: App.manualSaving; onTriggered: window.slowManualSave=true }
    Connections { target: App; function onChanged() { if(!App.manualSaving)window.slowManualSave=false } }
    readonly property bool operationBusy: App.loading || App.exporting || App.pageLoading || slowManualSave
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
            title: qsTranslate("Scalar", "&Ver")
            objectName: "viewTitleBarMenu"
            Component.onCompleted: windowFrame.useThemedMenu(this)
            Action { property string commandId: "fullscreen"; objectName: "viewFullScreenAction"; text: window.visibility===Window.FullScreen ? qsTranslate("Scalar", "Sair da tela cheia") : qsTranslate("Scalar", "Tela cheia"); checkable: true; checked: window.visibility===Window.FullScreen; onTriggered: window.toggleFullScreen() }
        }
        C.TitleBarMenu {
            title: qsTranslate("Scalar", "&Sobre")
            objectName: "aboutTitleBarMenu"
            Component.onCompleted: windowFrame.useThemedMenu(this)
            Action {
                objectName: "versionUpdatesAction"
                text: qsTranslate("Scalar", "Versão e atualizações")
                onTriggered: updateDialog.open()
            }
            Action { property string commandId: ""; objectName: "developerProfileAction"; text: qsTranslate("Scalar", "Desenvolvedor"); onTriggered: Qt.openUrlExternally("https://github.com/jefersonapps") }
            Action { property string commandId: "commands"; objectName: "commandPaletteAction"; text: qsTranslate("Scalar", "Paleta de comandos"); onTriggered: commandPalette.open() }
            Action { property string commandId: ""; objectName: "contributeAction"; text: qsTranslate("Scalar", "Contribuir com o projeto"); onTriggered: contribution.open() }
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
        enabled: !App.leaving && !window.operationBusy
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
        enabled: !App.leaving && !window.operationBusy && !commandPalette.visible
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
        EditorPage { overlaysOpen: App.leaving || window.operationBusy || contribution.visible || commandPalette.visible || settings.visible || saveFile.visible || openFile.visible || imageFile.visible || pdfFile.visible || exportFile.visible || pdfImport.visible || newProject.visible || recovery.visible; onBackRequested: App.requestHome(); onSaveAsRequested: saveFile.openForProject(); onImportBoardRequested: openFile.open(); onImageRequested: imageFile.open(); onImportPdfRequested: pdfFile.open(); onExportPdfRequested: exportFile.openForProject(); onFullScreenRequested: window.toggleFullScreen() }
    }
    NewProjectDialog { id: newProject }
    SettingsDialog { id: settings }
    CommandPaletteDialog { id: commandPalette }
    ContributionDialog { id: contribution }
    UpdateDialog { id: updateDialog; updates: App.updates }
    ImportPdfDialog { id: pdfImport }
    FileDialog { id: pdfFile; title: qsTranslate("Scalar", "Importar PDF"); nameFilters: ["PDF (*.pdf)"]; onAccepted: App.inspectPdfFile(selectedFile) }
    FileDialog { id: openFile; objectName: "importBoardFileDialog"; title: qsTranslate("Scalar", "Importar quadro"); nameFilters: [qsTranslate("Scalar", "Quadros Scalar (*.scalar *.board *.zip)")]; onAccepted: { window.homeFolder=""; App.open(selectedFile) } }
    FileDialog {
        id: saveFile; objectName: "saveBoardFileDialog"; title: qsTranslate("Scalar", "Salvar quadro completo como")
        fileMode: FileDialog.SaveFile; defaultSuffix: "scalar"; nameFilters: [qsTranslate("Scalar", "Quadro Scalar (*.scalar)")]
        function openForProject() { selectedFile=App.suggestedSaveFile(currentFolder,App.projectName,"scalar");open() }
        onAccepted: App.saveAs(selectedFile)
    }
    FileDialog {
        id: exportFile; objectName: "exportPdfFileDialog"
        title: qsTranslate("Scalar", "Exportar todas as páginas como PDF")
        fileMode: FileDialog.SaveFile; defaultSuffix: "pdf"; nameFilters: ["PDF (*.pdf)"]
        function openForProject() { selectedFile=App.suggestedPdfExportFile(currentFolder);open() }
        onAccepted: App.exportPdf(selectedFile)
    }
    FileDialog { id: imageFile; title: qsTranslate("Scalar", "Importar imagens"); fileMode: FileDialog.OpenFiles; nameFilters: [qsTranslate("Scalar", "Imagens (*.png *.jpg *.jpeg *.webp *.bmp *.svg)")]; onAccepted: { if(pageLoader.item) pageLoader.item.insertImages(selectedFiles) } }
    C.ModernDialog {
        id: operationDialog
        objectName: "projectOperationDialog"
        property string operation: "opening"
        property bool wasBusy: false
        property bool openingDelayElapsed: false
        readonly property bool loadingBoard: operation==="opening" || operation==="importing"
        readonly property bool openingPending: window.operationBusy && loadingBoard && !App.leaving
        onOpeningPendingChanged: if(!openingPending)openingDelayElapsed=false
        Timer {
            interval: window.progressDialogDelay
            running: operationDialog.openingPending
            repeat: false
            onTriggered: operationDialog.openingDelayElapsed=true
        }
        function updateOperation() {
            if(App.manualSaving) operation="saving"
            else if(App.loading) operation=App.importingProject ? "importing" : "opening"
            else if(App.pageLoading) {
                if(!wasBusy || !loadingBoard) operation="page"
            } else if(App.exporting) operation="export"
            // Keep the completed operation's text during the closing animation.
            wasBusy=window.operationBusy
        }
        Component.onCompleted: updateOperation()
        Connections { target: App; function onChanged() { operationDialog.updateOperation() } }
        visible: window.operationBusy && !App.leaving
                 && (!loadingBoard || openingDelayElapsed)
                 && (operation!=="saving" || window.slowManualSave)
        closePolicy: Popup.NoAutoClose
        contentItem: ColumnLayout {
            spacing: Theme.lg
            BusyIndicator { objectName: "projectOperationSpinner"; Layout.alignment: Qt.AlignHCenter; running: operationDialog.visible && window.operationBusy && !App.leaving }
            Text {
                objectName: "projectOperationTitle"
                Layout.fillWidth: true
                text: {
                    switch (operationDialog.operation) {
                    case "importing": return qsTranslate("Scalar", "Importando quadro")
                    case "opening": return qsTranslate("Scalar", "Abrindo quadro")
                    case "page": return qsTranslate("Scalar", "Carregando página")
                    case "saving": return qsTranslate("Scalar", "Salvando quadro")
                    default: return qsTranslate("Scalar", "Exportando")
                    }
                }
                color: Theme.text; font.pixelSize: Theme.heading; font.weight: Font.DemiBold
                horizontalAlignment: Text.AlignHCenter
            }
            Text {
                objectName: "projectOperationDescription"
                Layout.fillWidth: true
                text: {
                    switch (operationDialog.operation) {
                    case "importing": return qsTranslate("Scalar", "Aguarde enquanto o Scalar adiciona o quadro à sua biblioteca.")
                    case "opening": return qsTranslate("Scalar", "Aguarde enquanto a primeira página é preparada.")
                    case "page": return qsTranslate("Scalar", "Aguarde enquanto esta página é preparada.")
                    default: return qsTranslate("Scalar", "Aguarde enquanto o arquivo é gerado. Quadros com muitas páginas podem levar mais tempo.")
                    }
                }
                color: Theme.secondary; font.pixelSize: Theme.body
                wrapMode: Text.WordWrap; horizontalAlignment: Text.AlignHCenter
            }
        }
    }
    C.ModernDialog {
        id: savingDialog
        objectName: "savingBeforeLeavingDialog"
        property bool saveDelayElapsed: false
        readonly property bool waitingForSave: App.leaving && App.leaveError === ""
        onWaitingForSaveChanged: if(!waitingForSave)saveDelayElapsed=false
        Timer {
            interval: window.progressDialogDelay
            running: savingDialog.waitingForSave
            onTriggered: savingDialog.saveDelayElapsed=true
        }
        visible: App.leaving && (saveDelayElapsed || App.leaveError !== "")
        closePolicy: Popup.NoAutoClose
        contentItem: ColumnLayout {
            spacing: Theme.lg
            BusyIndicator { objectName: "savingBeforeLeavingSpinner"; Layout.alignment: Qt.AlignHCenter; running: App.leaving && App.leaveError===""; visible: running }
            Text { Layout.fillWidth: true; text: App.leaveError ? qsTranslate("Scalar", "Não foi possível salvar") : qsTranslate("Scalar", "Salvando"); color: Theme.text; font.pixelSize: Theme.heading; font.weight: Font.DemiBold; horizontalAlignment: Text.AlignHCenter }
            Text { Layout.fillWidth: true; text: App.leaveError || qsTranslate("Scalar", "Aguarde enquanto suas alterações são salvas."); color: Theme.secondary; font.pixelSize: Theme.body; wrapMode: Text.WordWrap; horizontalAlignment: Text.AlignHCenter }
            C.ActionButton { objectName: "retryLeavingSaveButton"; visible: App.leaveError!==""; Layout.fillWidth: true; text: qsTranslate("Scalar", "Tentar novamente"); primary: true; onClicked: App.retryLeaving() }
            C.ActionButton { objectName: "cancelLeavingSaveButton"; visible: App.leaveError!==""; Layout.fillWidth: true; text: qsTranslate("Scalar", "Continuar editando"); onClicked: App.cancelLeaving() }
        }
    }
    C.ModernDialog {
        id: recovery
        closePolicy: Popup.NoAutoClose
        contentItem: ColumnLayout {
            spacing: Theme.lg
            Text { text: qsTranslate("Scalar", "Suas ideias continuam aqui"); color: Theme.text; font.pixelSize: Theme.heading; font.weight: Font.DemiBold; Layout.fillWidth: true; wrapMode: Text.WordWrap }
            Text { text: qsTranslate("Scalar", "Encontramos alterações de uma sessão não finalizada. Deseja recuperar o último quadro?"); color: Theme.secondary; font.pixelSize: Theme.body; Layout.fillWidth: true; wrapMode: Text.WordWrap }
            C.ActionButton { text: qsTranslate("Scalar", "Recuperar quadro"); primary: true; Layout.fillWidth: true; onClicked: { App.recover(); recovery.close() } }
            C.ActionButton { text: qsTranslate("Scalar", "Descartar recuperação"); Layout.fillWidth: true; onClicked: { App.discardRecovery(); recovery.close() } }
        }
    }
    Component.onCompleted: {
        App.detectToolbarBlurSupport(window)
        if(App.recoveryAvailable) recovery.open()
    }
    Shortcut { sequences: App.commands.bindings.open; enabled: !contribution.visible && !commandPalette.visible && !(App.active && pageLoader.item && pageLoader.item.browserFocused) && !App.leaving && !window.operationBusy && !settings.visible && !newProject.visible && !recovery.visible; onActivated: openFile.open() }
    Shortcut { sequences: App.commands.bindings.new; enabled: !contribution.visible && !commandPalette.visible && !(App.active && pageLoader.item && pageLoader.item.browserFocused) && !App.leaving && !window.operationBusy && !settings.visible && !newProject.visible && !recovery.visible; onActivated: newProject.open() }
    Shortcut { sequences: App.commands.bindings.fullscreen; enabled: !commandPalette.visible; onActivated: window.toggleFullScreen() }
    Shortcut { sequences: App.commands.bindings.commands; enabled: !contribution.visible && !commandPalette.visible && !App.leaving && !window.operationBusy && !recovery.visible; onActivated: commandPalette.open() }
}
