import QtQuick
import QtQuick.Controls
import "../theme"

Text {
    id: title
    textFormat: Text.PlainText
    elide: Text.ElideRight
    color: Theme.text
    font.pixelSize: Theme.body
    font.weight: Font.DemiBold

    HoverHandler {
        id: titleHover
        objectName: "projectTitleHover"
        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad | PointerDevice.Stylus
    }
    ToolTip.visible: title.visible && titleHover.hovered && title.text.length > 0
    ToolTip.text: title.text
    ToolTip.delay: Theme.tooltipDelay
}
