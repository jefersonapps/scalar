import QtQuick
import QtQuick.Controls
import "../theme"
TextField {
    id: root
    implicitHeight: Theme.touch
    color: Theme.text
    placeholderTextColor: Theme.secondary
    font.pixelSize: Theme.body
    leftPadding: Theme.lg
    rightPadding: Theme.lg
    selectByMouse: true
    property bool numericDrag: validator && validator.bottom!==undefined && validator.top!==undefined
    property real numericMinimum: validator && validator.bottom!==undefined ? validator.bottom : -1000000000
    property real numericMaximum: validator && validator.top!==undefined ? validator.top : 1000000000
    property real numericStep: 0
    NumericScrubber {
        input: root
        enabled: root.numericDrag && root.enabled && !root.readOnly
        minimum: root.numericMinimum; maximum: root.numericMaximum; step: root.numericStep
        onEdited: {root.textEdited();if(root.acceptableInput)root.editingFinished()}
        onFinished: if(root.acceptableInput){root.editingFinished();root.accepted()}
    }
    background: Rectangle {
        radius: Theme.radiusMedium
        color: Theme.background
        border.width: root.activeFocus ? 2 : 1
        border.color: root.activeFocus ? Theme.accent : Theme.border
    }
}
