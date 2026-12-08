import QtQuick
import QtQuick.Layouts
import "../theme"
ColumnLayout {
    readonly property bool compact: parent && parent.width<Theme.mediumBreakpoint
    width: parent ? Math.min(Theme.homeContentWidth,parent.width-(compact?Theme.lg:Theme.xl)*2) : 0
    height: parent ? Math.max(0,parent.height-(compact?Theme.lg:Theme.xxl)*2) : 0
    anchors.centerIn: parent
    spacing: Theme.groupGap
}
