import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../theme"
GlassPanel {
    id: root
    readonly property bool popupOpen: stepMenu.visible || exports.visible || encoderDialog.visible
    property var recorder
    signal exportRequested(string format)
    signal stopRequested()
    objectName: "constructionTimeline"
    visible: recorder.recording || recorder.pending || recorder.count>0 || recorder.error!==""
    height: column.implicitHeight+Theme.sm*2
    radius: Theme.radiusMedium
    ColumnLayout {
        id: column
        anchors.fill: parent; anchors.margins: Theme.sm
        spacing: Theme.xs
        RowLayout {
            Layout.fillWidth: true; spacing: Theme.xs
            ActionButton {
                objectName: "stopConstructionButton"
                implicitHeight: 32
                text: root.width>=600 ? qsTranslate("Scalar", "Parar") : ""
                iconName: "stop"
                destructive: root.recorder.recording
                enabled: root.recorder.recording || root.recorder.playing || root.recorder.playhead>0
                tooltip: root.recorder.recording ? qsTranslate("Scalar", "Parar gravação") : qsTranslate("Scalar", "Parar reprodução e voltar ao início")
                Accessible.name: tooltip
                onClicked: {
                    if(root.recorder.recording) root.stopRequested()
                    else root.recorder.seek(0)
                }
            }
            IconButton { implicitWidth: 32; implicitHeight: 32; iconName: "previousStep"; label: qsTranslate("Scalar", "Passo anterior"); enabled: !root.recorder.recording && !root.recorder.pending && root.recorder.playhead>0; onClicked: root.recorder.seek(Math.ceil(root.recorder.playhead)-1) }
            IconButton { objectName: "constructionPlayButton"; implicitWidth: 32; implicitHeight: 32; iconName: root.recorder.playing ? "pause" : "play"; label: root.recorder.playing ? qsTranslate("Scalar", "Pausar construção") : qsTranslate("Scalar", "Reproduzir construção"); enabled: !root.recorder.recording && !root.recorder.pending && root.recorder.count>1; onClicked: root.recorder.togglePlayback() }
            IconButton { implicitWidth: 32; implicitHeight: 32; iconName: "nextStep"; label: qsTranslate("Scalar", "Próximo passo"); enabled: !root.recorder.recording && !root.recorder.pending && root.recorder.position<root.recorder.count-1; onClicked: root.recorder.seek(root.recorder.position+1) }
            Slider {
                id: scrubber
                objectName: "constructionTimelineSlider"
                Layout.fillWidth: true; Layout.minimumWidth: 40; implicitHeight: 32
                from: 0; to: Math.max(1,root.recorder.count-1)
                value: Math.max(0,root.recorder.playhead)
                enabled: !root.recorder.recording && !root.recorder.pending && root.recorder.count>1
                Accessible.name: qsTranslate("Scalar", "Passo da construção")
                onMoved: root.recorder.scrub(value)
                background: Rectangle {
                    x: scrubber.leftPadding+6; y: scrubber.topPadding+(scrubber.availableHeight-height)/2
                    width: Math.max(0,scrubber.availableWidth-12); height: 3; radius: 1.5; color: Theme.border
                    Rectangle { width: scrubber.visualPosition*parent.width; height: parent.height; radius: parent.radius; color: Theme.accent }
                }
                handle: Item {
                    objectName: "constructionPlayhead"
                    x: scrubber.leftPadding+scrubber.visualPosition*(scrubber.availableWidth-width)
                    y: scrubber.topPadding+(scrubber.availableHeight-height)/2
                    width: 12; height: 26
                    Rectangle { x: 5; y: 7; width: 2; height: 19; color: Theme.accent }
                    Canvas {
                        width: 12; height: 10
                        onPaint: {const c=getContext("2d");c.reset();c.beginPath();c.moveTo(0,0);c.lineTo(12,0);c.lineTo(12,5);c.lineTo(6,10);c.lineTo(0,5);c.closePath();c.fillStyle=Theme.accent;c.fill()}
                    }
                    MouseArea {
                        anchors.fill: parent; anchors.margins: -5
                        acceptedButtons: Qt.RightButton
                        onPressed: mouse => {
                            root.recorder.seek(Math.ceil(scrubber.value))
                            const p=mapToItem(root,mouse.x,mouse.y);stepMenu.x=Math.max(0,Math.min(p.x,root.width-stepMenu.width));stepMenu.y=-stepMenu.implicitHeight-Theme.sm;stepMenu.open()
                        }
                    }
                }
            }
            Text { text: root.recorder.position<0 ? Math.max(0,root.recorder.count-1)+qsTranslate("Scalar", " passos") : root.recorder.position+" / "+Math.max(0,root.recorder.count-1); color: Theme.secondary; font.pixelSize: Theme.caption }

            ActionButton {
                id: exportButton
                objectName: "constructionExportButton"
                implicitHeight: 32
                text: root.width>=600 ? qsTranslate("Scalar", "Exportar") : ""
                tooltip: qsTranslate("Scalar", "Exportar animação")
                iconName: "export"
                readonly property bool busy: root.recorder.exporting
                readonly property bool completed: root.recorder.exportStatus !== ""
                readonly property bool success: confirmation.running
                onCompletedChanged: {
                    if(completed) confirmation.restart()
                    else confirmation.stop()
                }
                Timer { id: confirmation; interval: 950 }
                Accessible.name: busy ? qsTranslate("Scalar", "Exportando animação") : success ? qsTranslate("Scalar", "Animação exportada") : tooltip
                enabled: !root.recorder.recording && !root.recorder.pending && !busy && !root.recorder.installingEncoder && root.recorder.count>1
                onClicked: exports.open()
                iconItem.opacity: busy || success ? 0 : 1
                Behavior on iconItem.opacity { NumberAnimation { duration: Theme.fast } }
                Icon {
                    x: exportButton.contentItem.x + exportButton.iconItem.x
                    anchors.verticalCenter: parent.verticalCenter
                    name: "progressRing"
                    color: Theme.dark ? "#59c8ef" : Theme.accent
                    opacity: exportButton.busy ? 1 : 0
                    Behavior on opacity { NumberAnimation { duration: Theme.fast } }
                    RotationAnimator on rotation {
                        running: exportButton.busy
                        from: 0; to: 360; duration: App.reducedEffects ? 1600 : 800
                        loops: Animation.Infinite
                    }
                }
                Icon {
                    x: exportButton.contentItem.x + exportButton.iconItem.x
                    anchors.verticalCenter: parent.verticalCenter
                    name: "check"
                    color: Theme.dark ? "#4ade94" : "#138450"
                    opacity: exportButton.success ? 1 : 0
                    scale: exportButton.success ? 1.1 : 0.65
                    Behavior on opacity { NumberAnimation { duration: Theme.fast } }
                    Behavior on scale {
                        NumberAnimation {
                            duration: App.reducedEffects ? 0 : 240
                            easing.type: Easing.OutBack
                        }
                    }
                }
            }
            IconButton { implicitWidth: 32; implicitHeight: 32; iconName: "close"; label: qsTranslate("Scalar", "Descartar gravação"); enabled: !root.recorder.recording && !root.recorder.pending && !root.recorder.exporting && !root.recorder.installingEncoder; onClicked: root.recorder.clear() }
        }
        Text { visible: root.recorder.error!==""; text: root.recorder.error; color: Theme.danger; font.pixelSize: Theme.caption; Layout.fillWidth: true; wrapMode: Text.WordWrap }
    }
    GlassPopover {
        id: stepMenu
        objectName: "constructionStepMenu"
        width: 200; padding: Theme.sm
        contentItem: MenuAction {
            objectName: "deleteConstructionStep"
            text: qsTranslate("Scalar", "Apagar passo"); iconName: "deleteStep"
            enabled: !root.recorder.recording && !root.recorder.pending && !root.recorder.exporting && root.recorder.position>=0
            onClicked: {stepMenu.close();root.recorder.deleteStep(root.recorder.position)}
        }
    }
    GlassPopover {
        id: exports
        y: -height-Theme.sm; x: Math.max(0,root.width-width); width: 220; padding: Theme.sm
        contentItem: ColumnLayout {
            spacing: Theme.xs
            MenuAction { text: qsTranslate("Scalar", "Vídeo MP4"); iconName: "export"; Layout.fillWidth: true; onClicked: {exports.close();root.exportRequested("mp4")} }
            MenuAction { text: qsTranslate("Scalar", "Animação GIF"); iconName: "export"; Layout.fillWidth: true; onClicked: {exports.close();root.exportRequested("gif")} }
        }
    }
    Connections {
        target: root.recorder
        function onEncoderRequired() { encoderDialog.open() }
        function onEncoderInstalled() { encoderDialog.close() }
    }
    ModernDialog {
        id: encoderDialog
        objectName: "constructionEncoderDialog"
        closePolicy: Popup.NoAutoClose
        contentItem: ColumnLayout {
            spacing: Theme.groupGap
            Text {
                text: qsTranslate("Scalar", "Instalar FFmpeg")
                color: Theme.text; font.pixelSize: Theme.heading; font.weight: Font.DemiBold
                Layout.fillWidth: true; wrapMode: Text.WordWrap
            }
            Text {
                text: root.recorder.installingEncoder
                    ? (root.recorder.encoderProgress < 91 ? qsTranslate("Scalar", "Baixando o FFmpeg") : qsTranslate("Scalar", "Verificando e preparando o FFmpeg"))
                    : qsTranslate("Scalar", "Para exportar GIFs e vídeos, o Scalar precisa do FFmpeg. Clique em Instalar para baixar e instalar o FFmpeg neste computador. A exportação continuará automaticamente.")
                color: Theme.secondary; font.pixelSize: Theme.body
                Layout.fillWidth: true; wrapMode: Text.WordWrap
            }
            ProgressBar {
                visible: root.recorder.installingEncoder
                Layout.fillWidth: true
                from: 0; to: 100; value: root.recorder.encoderProgress
                indeterminate: value === 0
                Accessible.name: qsTranslate("Scalar", "Progresso da instalação do FFmpeg")
            }
            Text {
                text: root.recorder.encoderError
                visible: text !== ""; color: Theme.danger; font.pixelSize: Theme.body
                Layout.fillWidth: true; wrapMode: Text.WordWrap
            }
            RowLayout {
                Layout.fillWidth: true
                ActionButton {
                    text: qsTranslate("Scalar", "Cancelar"); Layout.fillWidth: true; Layout.preferredWidth: 1
                    onClicked: {root.recorder.cancelEncoderInstall();encoderDialog.close()}
                }
                ActionButton {
                    objectName: "installConstructionEncoderButton"
                    text: qsTranslate("Scalar", "Instalar"); iconName: "import"; centerIconWithText: true; primary: true
                    enabled: !root.recorder.installingEncoder
                    Layout.fillWidth: true; Layout.preferredWidth: 1
                    onClicked: root.recorder.installEncoder()
                }
            }
        }
    }
}
