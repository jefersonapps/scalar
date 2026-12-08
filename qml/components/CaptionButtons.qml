import QtQuick
import QtQuick.Controls
import "../theme"
Row {
    id: root
    required property var frame
    required property var targetWindow
    Repeater {
        model: 3
        ToolButton {
            id: button
            required property int index
            objectName: ["captionMinimizeButton","captionMaximizeButton","captionCloseButton"][index]
            width: root.frame.captionButtonsWidth/3
            height: root.height
            readonly property bool hot: hovered || root.frame.hoveredButton===index+1
            Accessible.name: index===0 ? "Minimizar" : index===1 ? (root.targetWindow.visibility===Window.Maximized ? "Restaurar janela" : "Maximizar") : "Fechar"
            contentItem: Text {
                text: button.index===0 ? "\ue921" : button.index===1 ? (root.targetWindow.visibility===Window.Maximized ? "\ue923" : "\ue922") : "\ue8bb"
                font.family: "Segoe MDL2 Assets"; font.pixelSize: 10
                color: button.index===2 && button.hot ? "white" : Theme.text
                horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter
            }
            background: Rectangle { color: button.hot ? (button.index===2 ? "#c42b1c" : Theme.hover) : Theme.surface }
            onClicked: { if(index===0)root.frame.minimize();else if(index===1)root.frame.toggleMaximize();else root.frame.close() }
        }
    }
}
