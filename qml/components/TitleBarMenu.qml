import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../theme"
Menu {
    id: root
    padding: Theme.xs
    implicitWidth: Math.max(280,implicitContentWidth+leftPadding+rightPadding)
    font.pixelSize: Theme.body
    palette.windowText: Theme.text
    palette.text: Theme.text
    palette.highlightedText: Theme.text
    palette.window: Theme.surface
    palette.base: Theme.surface
    delegate: MenuItem {
        id: entry
        readonly property bool emphasized: enabled && (highlighted || hovered || down)
        implicitWidth: 280
        implicitHeight: Theme.menuItemHeight
        leftPadding: checkable ? Theme.xxl : Theme.md
        rightPadding: Theme.md
        topPadding: 0; bottomPadding: 0
        font.pixelSize: Theme.body
        contentItem: RowLayout {
            spacing: Theme.xl
            Text { clip: true; Layout.minimumWidth: 0; Layout.fillWidth: true; text: entry.text; elide: Text.ElideNone; color: entry.emphasized ? Theme.accentText : entry.enabled ? Theme.text : Theme.secondary; font: entry.font; verticalAlignment: Text.AlignVCenter }
            Text { visible: text!=="" && text!==qsTranslate("Scalar", "Sem atalho"); text: entry.action && entry.action.commandId ? App.commands.labels[entry.action.commandId] : ""; color: entry.emphasized ? Qt.rgba(1,1,1,.85) : Theme.secondary; font.pixelSize: Theme.caption }
        }
        indicator: Icon { name: "check"; width: Theme.lg; height: Theme.lg; x: Theme.sm; y: (entry.height-height)/2; visible: entry.checkable && entry.checked; color: entry.emphasized ? Theme.accentText : Theme.text }
        background: Rectangle {
            radius: Theme.radiusSmall
            color: entry.down ? Qt.darker(Theme.accent,1.12) : entry.emphasized ? Theme.accent : "transparent"
        }
    }
    background: Rectangle { color: Theme.surface; border.color: Theme.border; radius: Theme.radiusMedium }
}
