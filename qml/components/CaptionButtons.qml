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
            // Leave the title bar's border visible around the button backgrounds.
            topInset: root.frame.clientDecorated ? 1 : 0
            bottomInset: 1
            rightInset: root.frame.clientDecorated && index===2 ? 1 : 0
            readonly property bool hot: hovered || root.frame.hoveredButton===index+1
            Accessible.name: index===0 ? qsTranslate("Scalar", "Minimizar") : index===1 ? (root.targetWindow.visibility===Window.Maximized ? qsTranslate("Scalar", "Restaurar janela") : qsTranslate("Scalar", "Maximizar")) : qsTranslate("Scalar", "Fechar")
            contentItem: Loader {
                sourceComponent: root.frame.clientDecorated ? drawnIcon : nativeGlyph
                readonly property color iconColor: button.index===2 && button.hot ? "white" : Theme.text
                id: iconLoader
                Component {
                    id: drawnIcon
                    Item {
                        Icon {
                            anchors.centerIn: parent
                            width: 13; height: 13
                            name: button.index===0 ? "minus" : button.index===1
                                ? (root.targetWindow.visibility===Window.Maximized ? "windowRestore" : "windowMaximize")
                                : "close"
                            color: iconLoader.iconColor
                        }
                    }
                }
                Component {
                    id: nativeGlyph
                    Text {
                        text: button.index===0 ? "\ue921" : button.index===1 ? (root.targetWindow.visibility===Window.Maximized ? "\ue923" : "\ue922") : "\ue8bb"
                        font.family: "Segoe MDL2 Assets"; font.pixelSize: 10
                        color: iconLoader.iconColor
                        horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter
                    }
                }
            }
            background: Rectangle { color: button.hot ? (button.index===2 ? "#c42b1c" : Theme.hover) : Theme.surface }
            onClicked: { if(index===0)root.frame.minimize();else if(index===1)root.frame.toggleMaximize();else root.frame.close() }
        }
    }
}
