import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../components" as C
import "../theme"
C.ModernDialog {
    id: root
    objectName: "commandPaletteDialog"
    width: Math.min(800,parent.width-Theme.xxl)
    height: Math.min(720,parent.height-Theme.xxl)
    readonly property var entries: App.commands.entries
    readonly property var filtered: {
        const query=search.text.toLocaleLowerCase().trim()
        return entries.filter(entry=>(entry.label+" "+entry.category+" "+entry.shortcut).toLocaleLowerCase().includes(query))
    }
    onOpened: search.forceActiveFocus()
    onClosed: { capture.close();restore.close() }
    contentItem: ColumnLayout {
        spacing: Theme.groupGap
        RowLayout {
            Layout.fillWidth: true
            Text { Layout.fillWidth: true; text: qsTranslate("Scalar", "Paleta de comandos"); color: Theme.text; font.pixelSize: Theme.heading; font.weight: Font.DemiBold }
            C.IconButton { iconName: "close"; label: qsTranslate("Scalar", "Fechar paleta de comandos"); onClicked: root.close() }
        }
        Text { Layout.fillWidth: true; text: qsTranslate("Scalar", "Clique em um atalho para substituí-lo. As alterações são salvas automaticamente."); wrapMode: Text.WordWrap; color: Theme.secondary; font.pixelSize: Theme.body }
        C.Field { id: search; objectName: "commandSearchField"; Layout.fillWidth: true; placeholderText: qsTranslate("Scalar", "Buscar comando, categoria ou atalho") }
        ListView {
            id: list
            objectName: "commandList"
            Layout.fillWidth: true; Layout.fillHeight: true
            clip: true; spacing: Theme.xs
            flickableDirection: Flickable.VerticalFlick
            boundsBehavior: Flickable.StopAtBounds; boundsMovement: Flickable.StopAtBounds
            model: root.filtered
            FontMetrics { id: scrollMetrics; font.pixelSize: Theme.body }
            WheelHandler {
                id: listWheel
                target: null
                acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                onWheel: event => {
                    const delta = event.pixelDelta.y !== 0 ? event.pixelDelta.y
                        : event.angleDelta.y / 120 * Qt.styleHints.wheelScrollLines * scrollMetrics.height
                    if (delta === 0) return
                    list.cancelFlick()
                    const end = list.originY + Math.max(0, list.contentHeight - list.height)
                    list.contentY = Math.max(list.originY, Math.min(end, list.contentY - delta))
                    event.accepted = true
                }
            }
            delegate: Rectangle {
                required property var modelData
                width: list.width; height: 66; radius: Theme.radiusSmall
                color: Theme.surface; border.color: Theme.border
                RowLayout {
                    anchors.fill: parent; anchors.margins: Theme.controlGap; spacing: Theme.groupGap
                    ColumnLayout {
                        Layout.fillWidth: true; spacing: Theme.xs
                        Text { clip: true; Layout.minimumWidth: 0; Layout.fillWidth: true; text: modelData.label; elide: Text.ElideNone; color: Theme.text; font.pixelSize: Theme.body }
                        Text { text: modelData.category; color: Theme.secondary; font.pixelSize: Theme.caption }
                    }
                    C.ActionButton {
                        objectName: "commandShortcut_"+modelData.id
                        Layout.preferredWidth: Math.min(240,root.width*.36)
                        text: modelData.shortcut
                        tooltip: modelData.editable ? qsTranslate("Scalar", "Alterar atalho: ")+modelData.label : qsTranslate("Scalar", "Gesto ou tecla de navegação fixa")
                        enabled: modelData.editable
                        onClicked: capture.edit(modelData)
                    }
                }
            }
            ScrollBar.vertical: C.OverlayScrollBar {
                x: list.width-width; y: 0; height: list.height
                active: list.movingVertically || listWheel.active || hovered || pressed
            }
            Text { anchors.centerIn: parent; visible: list.count===0; text: qsTranslate("Scalar", "Nenhum comando encontrado."); color: Theme.secondary; font.pixelSize: Theme.body }
        }
        Text { Layout.fillWidth: true; text: qsTranslate("Scalar", "Gestos e teclas de navegação são fixos. Campos de texto mantêm os atalhos nativos de edição."); color: Theme.secondary; wrapMode: Text.WordWrap; font.pixelSize: Theme.caption }
        RowLayout {
            Layout.fillWidth: true; spacing: Theme.controlGap
            C.ActionButton { objectName: "restoreCommandDefaultsButton"; text: qsTranslate("Scalar", "Restaurar padrões de fábrica"); onClicked: restore.open() }
            Item { Layout.fillWidth: true }
            C.ActionButton { text: qsTranslate("Scalar", "Fechar"); onClicked: root.close() }
        }
    }
    C.ModernDialog {
        id: capture
        objectName: "captureCommandShortcutDialog"
        property string commandId: ""
        property string commandLabel: ""
        property string proposed: ""
        property string error: ""
        closePolicy: Popup.NoAutoClose
        function edit(entry) {
            commandId=entry.id;commandLabel=entry.label;proposed="";error=""
            open()
        }
        onOpened: captureKeys.forceActiveFocus()
        onClosed: search.forceActiveFocus()
        contentItem: FocusScope {
            id: captureKeys
            objectName: "commandShortcutCaptureArea"
            implicitWidth: captureColumn.implicitWidth
            implicitHeight: captureColumn.implicitHeight
            Keys.onShortcutOverride: event => event.accepted=true
            Keys.onPressed: event => {
                event.accepted=true
                if(event.isAutoRepeat)return
                if(event.key===Qt.Key_Escape){capture.close();return}
                const sequence=App.commands.capture(event.key,event.modifiers)
                if(sequence.length===0)return
                capture.proposed=sequence
                capture.error=App.commands.conflict(capture.commandId,sequence)
            }
            ColumnLayout {
                id: captureColumn
                anchors.left: parent.left; anchors.right: parent.right
                spacing: Theme.groupGap
                Text { Layout.fillWidth: true; text: qsTranslate("Scalar", "Alterar atalho"); color: Theme.text; font.pixelSize: Theme.heading; font.weight: Font.DemiBold }
                Text { Layout.fillWidth: true; text: capture.commandLabel; color: Theme.text; wrapMode: Text.WordWrap; font.pixelSize: Theme.body }
                Text { Layout.fillWidth: true; text: qsTranslate("Scalar", "Pressione a nova combinação de teclas. Esc cancela a alteração."); color: Theme.secondary; wrapMode: Text.WordWrap; font.pixelSize: Theme.caption }
                Rectangle {
                    Layout.fillWidth: true; implicitHeight: Theme.touch+Theme.lg
                    radius: Theme.radiusMedium; color: Theme.background; border.color: capture.error ? Theme.danger : Theme.accent
                    Text { objectName: "proposedCommandShortcut"; anchors.centerIn: parent; text: capture.proposed || qsTranslate("Scalar", "Aguardando teclas"); color: Theme.text; font.pixelSize: Theme.heading }
                }
                Text { objectName: "commandShortcutConflict"; Layout.fillWidth: true; visible: capture.error!==""; text: capture.error; color: Theme.danger; wrapMode: Text.WordWrap; font.pixelSize: Theme.body }
                RowLayout {
                    Layout.fillWidth: true
                    C.ActionButton { objectName: "clearCommandShortcutButton"; text: qsTranslate("Scalar", "Remover atalho"); onClicked: { const error=App.commands.setShortcut(capture.commandId,"");if(error)capture.error=error;else capture.close() } }
                    Item { Layout.fillWidth: true }
                    C.ActionButton { text: qsTranslate("Scalar", "Cancelar"); onClicked: capture.close() }
                    C.ActionButton { objectName: "saveCommandShortcutButton"; text: qsTranslate("Scalar", "Salvar"); primary: true; enabled: capture.proposed!=="" && capture.error===""; onClicked: { const error=App.commands.setShortcut(capture.commandId,capture.proposed);if(error)capture.error=error;else capture.close() } }
                }
            }
        }
    }
    C.ModernDialog {
        id: restore
        objectName: "restoreCommandDefaultsDialog"
        contentItem: ColumnLayout {
            spacing: Theme.groupGap
            Text { Layout.fillWidth: true; text: qsTranslate("Scalar", "Restaurar atalhos de fábrica?"); color: Theme.text; font.pixelSize: Theme.heading; font.weight: Font.DemiBold; wrapMode: Text.WordWrap }
            Text { Layout.fillWidth: true; text: qsTranslate("Scalar", "Todos os atalhos personalizados serão substituídos pelos padrões do aplicativo."); color: Theme.secondary; font.pixelSize: Theme.body; wrapMode: Text.WordWrap }
            RowLayout {
                C.ActionButton { Layout.fillWidth: true; text: qsTranslate("Scalar", "Cancelar"); onClicked: restore.close() }
                C.ActionButton { objectName: "confirmRestoreCommandDefaultsButton"; Layout.fillWidth: true; text: qsTranslate("Scalar", "Restaurar padrões"); primary: true; onClicked: { App.commands.resetDefaults();restore.close() } }
            }
        }
    }
}
