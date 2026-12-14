import QtQuick

Item {
    id: root
    readonly property bool numericCursorArea: true
    property var input
    property real minimum: -1000000000
    property real maximum: 1000000000
    property real step: 0
    property real initialValue: 0
    property real dragStep: 1
    property int precision: 0
    property bool comma: false
    signal edited()
    signal finished()
    anchors.fill: parent
    enabled: input && input.enabled && !input.readOnly
    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.NoButton
        hoverEnabled: true
        cursorShape: Qt.SizeHorCursor
    }
    TapHandler {
        onTapped: point => {
            root.input.forceActiveFocus()
            root.input.cursorPosition=root.input.positionAt(point.position.x,point.position.y)
        }
        onDoubleTapped: root.input.selectAll()
    }
    DragHandler {
        id: drag
        target: null
        acceptedDevices: PointerDevice.Mouse | PointerDevice.Stylus | PointerDevice.TouchPad
        grabPermissions: PointerHandler.CanTakeOverFromAnything
        cursorShape: Qt.SizeHorCursor
        onActiveChanged: {
            App.setNumericDragCursor(root,active)
            if(active){
                const value=Number(root.input.text.replace(",","."))
                root.initialValue=isFinite(value) ? value : Math.max(root.minimum,Math.min(root.maximum,0))
                root.comma=root.input.text.indexOf(",")>=0
                const fraction=root.input.text.replace(",",".").split(".")[1] || ""
                root.precision=Math.min(4,fraction.length)
                root.dragStep=root.step>0 ? root.step : Math.pow(10,-root.precision)
                if(root.step>0)root.precision=Math.min(6,(String(root.step).split(".")[1] || "").length)
                root.input.deselect()
            }else root.finished()
        }
        onActiveTranslationChanged: {
            if(!active)return
            const increments=Math.round(activeTranslation.x/4)
            const value=Math.max(root.minimum,Math.min(root.maximum,root.initialValue+increments*root.dragStep))
            const formatted=value.toFixed(root.precision)
            // Use TextInput editing methods so the field keeps its value binding.
            root.input.remove(0,root.input.length)
            root.input.insert(0,root.comma ? formatted.replace(".",",") : formatted)
            root.edited()
        }
    }
}
