import QtQuick
import QtQuick.Controls
import "../theme"
ComboBox {
    id: root
    property var labels: null
    // All selectors use arrays. Read the same label even before Qt creates delegates.
    function labelAt(i) {
        const label = labels && labels[i] !== undefined ? labels[i] : model[i]
        return String(label ?? "").trim() || qsTranslate("Scalar", "Indisponível")
    }
    function validIndex(i) { return model && i >= 0 && i < model.length ? i : 0 }
    displayText: model && model.length ? labelAt(validIndex(currentIndex)) : qsTranslate("Scalar", "Indisponível")
    enabled: count > 0
    implicitHeight: Theme.controlHeight
    font.pixelSize: Theme.body
    leftPadding: Theme.lg
    rightPadding: Theme.lg+Theme.icon+Theme.sm
    contentItem: Text { clip: true; text: root.displayText; color: Theme.text; font: root.font; elide: Text.ElideNone; verticalAlignment: Text.AlignVCenter }
    indicator: Icon { name: "chevron"; x: root.width-width-Theme.lg; y: (root.height-height)/2 }
    background: Rectangle { color: Theme.background; radius: Theme.radiusMedium; border.color: root.activeFocus ? Theme.accent : Theme.border }
    delegate: ItemDelegate {
        width: ListView.view ? ListView.view.width : root.popup.availableWidth
        height: Theme.controlHeight
        leftPadding: Theme.lg; rightPadding: Theme.lg
        hoverEnabled: true
        contentItem: Text { clip: true; text: root.labelAt(index); color: Theme.text; font.pixelSize: Theme.body; rightPadding: Theme.icon+Theme.sm; elide: Text.ElideNone; verticalAlignment: Text.AlignVCenter }
        background: Rectangle { color: down ? Theme.pressed : hovered || highlighted ? Theme.hover : "transparent"; radius: Theme.radiusSmall }
        Icon { anchors.right: parent.right; anchors.rightMargin: Theme.lg; anchors.verticalCenter: parent.verticalCenter; name: "check"; color: Theme.accent; visible: index===root.currentIndex }
        highlighted: root.highlightedIndex === index
    }
    popup: GlassPopover {
        y: root.height+Theme.xs; width: Math.max(root.width,180); padding: Theme.sm
        modal: true
        dim: false
        closePolicy: Popup.CloseOnEscape | (root.editable ? Popup.CloseOnPressOutside : Popup.CloseOnPressOutsideParent)
        implicitHeight: Math.min(contentItem.implicitHeight+Theme.lg,Theme.controlHeight*6)
        contentItem: ListView { clip: true; implicitHeight: contentHeight; model: root.popup.visible ? root.delegateModel : null; currentIndex: root.highlightedIndex; ScrollIndicator.vertical: ScrollIndicator {} }
    }
}
