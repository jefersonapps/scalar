import QtQuick
import QtQuick.Layouts
import "../theme"

Rectangle {
    id: root
    property string title: ""
    default property alias fields: fieldColumn.data
    implicitHeight: body.implicitHeight+Theme.md*2
    radius: Theme.radiusMedium
    color: Theme.background
    border.color: Theme.border
    data: ColumnLayout {
        id: body
        x: Theme.md; y: Theme.md; width: Math.max(0,root.width-Theme.md*2)
        spacing: Theme.md
        Text { text: root.title; color: Theme.text; font.pixelSize: Theme.body; font.weight: Font.DemiBold; Layout.fillWidth: true; wrapMode: Text.WordWrap }
        ColumnLayout { id: fieldColumn; Layout.fillWidth: true; spacing: Theme.controlGap }
    }
}
