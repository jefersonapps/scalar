import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../theme"
AbstractButton {
    id: root
    property string fontFamily: App.defaultTextFont
    signal picked(string family)
    readonly property bool expanded: popup.visible
    implicitHeight: Theme.controlHeight
    implicitWidth: Theme.propertiesWidth
    hoverEnabled: true
    FontMetrics { id: scrollMetrics;font.pixelSize: Theme.body }
    Accessible.name: qsTranslate("Scalar", "Escolher fonte")
    function familyLabel(family) {
        const name=family.replace(/\s*\[[^\]]*\]/g,"").trim()
        return name===App.defaultTextFont.replace(/\s*\[[^\]]*\]/g,"").trim() ? "LaTeX" : name
    }
    readonly property var entries: {
        const unique={};const result=[]
        for(const family of App.fontFamilies){
            const label=familyLabel(family)
            if(unique[label]===undefined){unique[label]=result.length;result.push({label:label,family:family})}
            else if(family===label)result[unique[label]].family=family
        }
        return result
    }
    readonly property var filteredEntries: {
        const query=search.text.trim().toLocaleLowerCase()
        return entries.filter(entry=>entry.label.toLocaleLowerCase().indexOf(query)>=0)
    }
    contentItem: RowLayout {
        spacing: Theme.controlGap
        Text { clip: true; Layout.minimumWidth: 0; Layout.fillWidth: true;Layout.fillHeight: true;text: root.familyLabel(root.fontFamily) || root.familyLabel(App.defaultTextFont);color: Theme.text;font.pixelSize: Theme.body;elide: Text.ElideNone;verticalAlignment: Text.AlignVCenter }
        Icon { name: "chevron";color: Theme.text }
    }
    leftPadding: Theme.lg;rightPadding: Theme.lg
    topPadding: 0;bottomPadding: 0
    background: Rectangle { color: root.hovered ? Theme.hover : Theme.background;radius: Theme.radiusMedium;border.color: popup.visible ? Theme.accent : Theme.border }
    onClicked: popup.visible ? popup.close() : popup.open()
    Popup {
        id: popup;objectName: "fontPickerPopup"
        parent: Overlay.overlay
        width: Math.min(Math.max(root.width,320),root.Window.window ? root.Window.window.width-Theme.lg*2 : 320)
        height: Math.min(Theme.touch*9,root.Window.window ? root.Window.window.height-Theme.xxl*2 : Theme.touch*9)
        padding: Theme.panelPadding;margins: Theme.lg;focus: true
        modal: false;dim: true
        Overlay.modeless: MouseArea {
            acceptedButtons: Qt.AllButtons
            onPressed: mouse => mouse.accepted=true
            onClicked: popup.close()
            onWheel: wheel => wheel.accepted=true
        }
        background: GlassPanel { radius: Theme.radiusLarge }
        closePolicy: Popup.CloseOnEscape
        onAboutToShow: {
            const position=root.mapToItem(Overlay.overlay,0,root.height+Theme.xs)
            x=Math.max(Theme.lg,Math.min(position.x,(root.Window.window ? root.Window.window.width : position.x+width)-width-Theme.lg));y=position.y
        }
        onOpened: { search.clear();list.currentIndex=-1;list.positionViewAtBeginning();search.forceActiveFocus() }
        contentItem: ColumnLayout {
            spacing: Theme.sm
            Field {
                id: search;objectName: "fontSearchField"
                Layout.fillWidth: true;placeholderText: qsTranslate("Scalar", "Buscar fonte")
                onTextChanged: { list.currentIndex=-1;list.positionViewAtBeginning() }
                Keys.onDownPressed: { if(list.count){list.currentIndex=0;list.forceActiveFocus()} }
                onAccepted: if(root.filteredEntries.length){root.picked(root.filteredEntries[0].family);popup.close()}
            }
            Text {
                Layout.fillWidth: true
                text: root.filteredEntries.length+qsTranslate("Scalar", " de ")+root.entries.length+qsTranslate("Scalar", " fontes")
                color: Theme.secondary;font.pixelSize: Theme.caption
            }
            ScrollView {
                id: fontScrollView
                Layout.fillWidth: true;Layout.fillHeight: true
                clip: true
                wheelEnabled: false
                contentWidth: availableWidth
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                ScrollBar.vertical: ScrollBar {
                    objectName: "fontScrollBar"
                    parent: fontScrollView
                    x: fontScrollView.width-width
                    y: fontScrollView.topPadding
                    height: fontScrollView.availableHeight
                    policy: ScrollBar.AlwaysOn;minimumSize: 0.05
                    contentItem: Rectangle { implicitWidth: Theme.sm;implicitHeight: Theme.touch;radius: Theme.sm/2;color: Theme.secondary }
                    background: Rectangle { radius: Theme.sm/2;color: Theme.hover }
                }
                contentItem: ListView {
                    id: list;objectName: "fontList"
                    clip: true;model: root.filteredEntries;keyNavigationEnabled: true
                    boundsBehavior: Flickable.StopAtBounds
                    reuseItems: true
                    cacheBuffer: Theme.touch*2
                    // Mouse wheels scroll by the system's line setting, without a flick.
                    // Trackpads retain their precise pixel deltas.
                    WheelHandler {
                        target: null
                        onWheel: event => {
                            list.cancelFlick()
                            const delta=event.pixelDelta.y !== 0 ? event.pixelDelta.y
                                : event.angleDelta.y/120*Qt.styleHints.wheelScrollLines*scrollMetrics.height
                            list.contentY=Math.max(0,Math.min(Math.max(0,list.contentHeight-list.height),list.contentY-delta))
                            event.accepted=true
                        }
                    }
                    delegate: ItemDelegate {
                        id: option
                        required property var modelData
                        required property int index
                        objectName: "fontOption_"+index
                        width: list.width-Theme.lg;height: Theme.touch+Theme.xl
                        padding: Theme.md
                        hoverEnabled: true
                        clip: true
                        highlighted: ListView.isCurrentItem
                        contentItem: Item {
                            implicitHeight: Theme.xl+Theme.xs+Theme.lg
                            Item {
                                anchors.left: parent.left;anchors.right: parent.right;anchors.rightMargin: Theme.icon+Theme.md
                                height: parent.height
                                Text {
                                    objectName: "fontPreview_"+option.index
                                    width: parent.width;height: Theme.xl;clip: true
                                    text: option.modelData.label;color: Theme.text
                                    font: App.textFont(option.modelData.family,Theme.heading)
                                    elide: Text.ElideNone;verticalAlignment: Text.AlignVCenter
                                }
                                Text {
                                    y: Theme.xl+Theme.xs;width: parent.width;height: Theme.lg;clip: true
                                    text: option.modelData.label;color: Theme.secondary;font.pixelSize: Theme.caption
                                    elide: Text.ElideNone;verticalAlignment: Text.AlignVCenter
                                }
                            }
                            Icon { anchors.right: parent.right;anchors.verticalCenter: parent.verticalCenter;name: "check";color: Theme.accent;visible: root.familyLabel(root.fontFamily)===option.modelData.label }
                        }
                        background: Rectangle { objectName: "fontOptionBackground_"+option.index;color: option.hovered ? Theme.hover : option.highlighted || root.familyLabel(root.fontFamily)===option.modelData.label ? Theme.selectionSurface : "transparent";radius: Theme.radiusSmall }
                        onClicked: { root.picked(modelData.family);popup.close() }
                    }
                    Keys.onReturnPressed: if(currentIndex>=0){root.picked(root.filteredEntries[currentIndex].family);popup.close()}
                    Text { anchors.centerIn: parent;visible: list.count===0;text: qsTranslate("Scalar", "Nenhuma fonte encontrada");color: Theme.secondary;font.pixelSize: Theme.caption }
                }
            }
        }
    }
}
