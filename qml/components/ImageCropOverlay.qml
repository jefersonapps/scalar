import QtQuick
import "../theme"
Item {
    id: root
    objectName: "imageCropOverlay"
    property var canvas
    visible: canvas && canvas.imageCropping
    clip: true
    MouseArea {
        anchors.fill: parent
        onPressed: root.canvas.forceActiveFocus()
        onClicked: mouse => {
            const point=imageSpace.mapFromItem(root,mouse.x,mouse.y)
            if(point.x<0 || point.y<0 || point.x>imageSpace.width || point.y>imageSpace.height)
                root.canvas.applyImageCrop()
        }
        onDoubleClicked: root.canvas.applyImageCrop()
    }
    Item {
        id: imageSpace
        readonly property rect frame: root.canvas.selectionFrame
        readonly property rect crop: root.canvas.imageCropRect
        x: frame.x; y: frame.y; width: frame.width; height: frame.height
        rotation: root.canvas.selectionRotation; transformOrigin: Item.TopLeft
        readonly property real cropLeft: crop.x*width
        readonly property real cropTop: crop.y*height
        readonly property real cropRight: (crop.x+crop.width)*width
        readonly property real cropBottom: (crop.y+crop.height)*height
        Rectangle { x: 0; y: 0; width: imageSpace.cropLeft; height: imageSpace.height; color: "#aa000000" }
        Rectangle { x: imageSpace.cropRight; y: 0; width: imageSpace.width-x; height: imageSpace.height; color: "#aa000000" }
        Rectangle { x: imageSpace.cropLeft; y: 0; width: imageSpace.cropRight-x; height: imageSpace.cropTop; color: "#aa000000" }
        Rectangle { x: imageSpace.cropLeft; y: imageSpace.cropBottom; width: imageSpace.cropRight-x; height: imageSpace.height-y; color: "#aa000000" }
        Rectangle { x: imageSpace.cropLeft; y: imageSpace.cropTop; width: imageSpace.cropRight-x; height: imageSpace.cropBottom-y; color: "transparent"; border.color: "white"; border.width: 1 }
        Repeater {
            model: [{x:0,y:0},{x:.5,y:0},{x:1,y:0},{x:1,y:.5},{x:1,y:1},{x:.5,y:1},{x:0,y:1},{x:0,y:.5}]
            Item {
                id: handle
                required property var modelData
                required property int index
                objectName: "imageCropHandle_"+index
                x: imageSpace.cropLeft+(imageSpace.cropRight-imageSpace.cropLeft)*modelData.x-12
                y: imageSpace.cropTop+(imageSpace.cropBottom-imageSpace.cropTop)*modelData.y-12
                width: 24; height: 24
                Rectangle {
                    visible: handle.modelData.y!==.5
                    x: handle.modelData.x===0 ? 10 : handle.modelData.x===1 ? -6 : 2
                    y: handle.modelData.y===0 ? 10 : 9
                    width: 20; height: 5; color: "white"; border.color: "#171717"
                }
                Rectangle {
                    visible: handle.modelData.x!==.5
                    x: handle.modelData.x===0 ? 10 : 9
                    y: handle.modelData.y===0 ? 10 : handle.modelData.y===1 ? -6 : 2
                    width: 5; height: 20; color: "white"; border.color: "#171717"
                }
                MouseArea {
                    anchors.centerIn: parent; width: 34; height: 34
                    cursorShape: handle.modelData.x===.5 ? Qt.SizeVerCursor : handle.modelData.y===.5 ? Qt.SizeHorCursor : handle.modelData.x===handle.modelData.y ? Qt.SizeFDiagCursor : Qt.SizeBDiagCursor
                    preventStealing: true
                    property rect initial
                    property point start
                    onPressed: mouse => { initial=root.canvas.imageCropRect;start=mapToItem(imageSpace,mouse.x,mouse.y);root.canvas.forceActiveFocus() }
                    function dragTo(mouse) {
                        const point=mapToItem(imageSpace,mouse.x,mouse.y)
                        const dx=(point.x-start.x)/imageSpace.width,dy=(point.y-start.y)/imageSpace.height
                        let left=initial.x,right=initial.x+initial.width,top=initial.y,bottom=initial.y+initial.height
                        if(handle.modelData.x===0)left=Math.max(0,Math.min(right-.005,left+dx))
                        if(handle.modelData.x===1)right=Math.min(1,Math.max(left+.005,right+dx))
                        if(handle.modelData.y===0)top=Math.max(0,Math.min(bottom-.005,top+dy))
                        if(handle.modelData.y===1)bottom=Math.min(1,Math.max(top+.005,bottom+dy))
                        root.canvas.imageCropRect=Qt.rect(left,top,right-left,bottom-top)
                    }
                    onPositionChanged: mouse => { if(pressed)dragTo(mouse) }
                    onReleased: mouse => dragTo(mouse)
                }
            }
        }
    }
}
