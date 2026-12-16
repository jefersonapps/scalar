import QtQuick
import QtQuick.Layouts
import "../components" as C
import "../theme"
C.GlassPanel {
    id: root
    objectName: "floatingToolbar"
    // Concentric corners: inner button radius plus the inset (6 px).
    radius: Theme.radiusMedium + (Theme.toolbarHeight - Theme.touch) / 2
    property Item backdropSource: null
    property bool resizing: false
    readonly property bool overflowing: scroll.contentWidth > scroll.width
    shadowEnabled: !resizing
    readonly property bool plainAppearance: resizing || !App.toolbarBlurSupported || App.reducedEffects || App.disableToolbarBlur
    color: plainAppearance ? Theme.surface : "transparent"
    border.width: plainAppearance ? 1 : 0
    Loader {
        id: glass
        anchors.fill: parent
        active: root.backdropSource !== null && !root.plainAppearance
                && root.GraphicsInfo.api !== GraphicsInfo.Software
                && root.GraphicsInfo.api !== GraphicsInfo.Unknown
        source: active ? "ToolbarBlur.qml" : ""
        onLoaded: item.toolbar = root
    }
    Rectangle {
        anchors.fill: parent
        visible: !root.plainAppearance
        radius: root.radius
        gradient: Gradient {
            GradientStop { position: 0; color: Theme.dark ? "#b3333338" : "#ccefffff" }
            GradientStop { position: 1; color: Theme.dark ? "#a61b1b20" : "#b3ffffff" }
        }
        border.width: 1
        border.color: Theme.dark ? "#38808088" : "#30808088"
    }
    property alias penButton: penButton
    property alias markerButton: markerButton
    property alias eraserButton: eraserButton
    property alias shapesButton: shapesButton
    property alias rulerButton: rulerButton
    property alias compassButton: compassButton
    property bool hasRecording: false
    property bool recording: false
    property bool recordingEnabled: true
    signal recordingRequested()
    property bool geometryMagnet: false
    signal magnetToggled()
    property string activeTool: "pen"
    property color penColor: "#263345"
    property color markerColor: "#b98624"
    signal toolSelected(string tool)
    signal penOptionsRequested()
    signal shapeOptionsRequested()
    signal eraserOptionsRequested()
    signal imageRequested()
    signal geometryOptionsRequested()
    implicitWidth: row.implicitWidth+Theme.xl
    width: Math.min(implicitWidth,parent.width-Theme.xxl)
    implicitHeight: Theme.toolbarHeight
    WheelHandler {
        target: null
        enabled: scroll.interactive
        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
        onWheel: wheel => {
            const pixels=wheel.pixelDelta.x || wheel.pixelDelta.y
            const steps=(wheel.angleDelta.x || wheel.angleDelta.y)/120
            scroll.cancelFlick()
            scroll.scrollTo(scroll.contentX-(pixels || steps*(Theme.touch+row.spacing)))
            wheel.accepted=true
        }
    }
    PointHandler {
        id: penDrag
        target: null
        enabled: root.overflowing
        acceptedDevices: PointerDevice.Stylus
        property bool dragging: false
        property real startX: 0
        property real initialOffset: 0
        onActiveChanged: {
            dragging=false
            if(active){
                scroll.cancelFlick()
                startX=point.position.x
                initialOffset=scroll.contentX
            }
        }
        onPointChanged: {
            if(!active || !point.pressedButtons)return
            const distance=startX-point.position.x
            if(!dragging && Math.abs(distance)<Qt.styleHints.startDragDistance)return
            dragging=true
            scroll.scrollTo(initialOffset+distance)
        }
    }
    Flickable {
        id: scroll
        objectName: "floatingToolbarScroll"
        anchors.fill: parent; anchors.leftMargin: Theme.sm; anchors.rightMargin: Theme.sm; anchors.topMargin: Theme.xs; anchors.bottomMargin: Theme.xs
        contentWidth: row.implicitWidth; contentHeight: height
        interactive: contentWidth > width && !penDrag.dragging
        flickableDirection: Flickable.HorizontalFlick
        boundsBehavior: Flickable.StopAtBounds
        clip: true
        function scrollTo(offset) {
            contentX=Math.max(0,Math.min(contentWidth-width,offset))
        }
        onWidthChanged: scrollTo(contentX)
        onContentWidthChanged: scrollTo(contentX)
    RowLayout {
        id: row
        enabled: !penDrag.dragging
        y: (scroll.height-height)/2
        spacing: Theme.xs
        C.ToolButton { iconName: "select"; label: qsTranslate("Scalar", "Selecionar (")+App.commands.labels.select+qsTranslate("Scalar", ") · Shift para seleção múltipla"); selected: root.activeTool === "select"; onClicked: root.toolSelected("select") }
        C.ToolButton { objectName: "fragmentToolButton"; iconName: "fragment"; label: qsTranslate("Scalar", "Recortar trecho · selecione uma área e arraste para mover"); selected: root.activeTool === "fragment"; onClicked: root.toolSelected("fragment") }
        C.InkToolButton {
            id: penButton;objectName: "penToolButton"; iconName: "pen"
            inkColor: root.penColor
            label: qsTranslate("Scalar", "Caneta (")+App.commands.labels.pen+qsTranslate("Scalar", ") · ajustes na barra superior")
            selected: root.activeTool === "pen"
            onClicked: { if(root.activeTool === "pen") root.penOptionsRequested(); else root.toolSelected("pen") }
        }
        C.InkToolButton { id: markerButton;objectName: "markerToolButton"; iconName: "marker";inkColor: root.markerColor; label: qsTranslate("Scalar", "Marcador (")+App.commands.labels.marker+qsTranslate("Scalar", ") · Ctrl + clique para preencher uma região"); selected: root.activeTool === "marker"; onClicked: { if(selected) root.penOptionsRequested(); else root.toolSelected("marker") } }
        C.ToolButton { id: eraserButton;objectName: "eraserToolButton"; iconName: "eraser"; label: qsTranslate("Scalar", "Borracha por trecho (")+App.commands.labels.eraser+")"; selected: root.activeTool === "eraser"; onClicked: { if(root.activeTool === "eraser") root.eraserOptionsRequested(); else root.toolSelected("eraser") } }
        C.ToolButton { iconName: "hand"; label: qsTranslate("Scalar", "Mover quadro (")+App.commands.labels.hand+")"; selected: root.activeTool === "hand"; onClicked: root.toolSelected("hand") }
        C.ToolButton { iconName: "text"; label: qsTranslate("Scalar", "Texto e LaTeX (")+App.commands.labels.text+")"; selected: root.activeTool === "text"; onClicked: root.toolSelected("text") }
        C.IconButton { iconName: "image"; label: qsTranslate("Scalar", "Importar imagem"); onClicked: root.imageRequested() }
        C.ToolButton { id: shapesButton;objectName: "shapesToolButton"; iconName: "shapes"; label: qsTranslate("Scalar", "Formas geométricas · escolher forma"); selected: ["line","circle","ellipse","triangle","rectangle"].indexOf(root.activeTool) >= 0; onClicked: root.shapeOptionsRequested() }
        C.ToolButton { id: rulerButton;objectName: "rulerToolButton"; iconName: "ruler"; label: qsTranslate("Scalar", "Régua · ajustes na barra superior"); selected: root.activeTool === "ruler"; onClicked: { if(selected) root.geometryOptionsRequested(); else root.toolSelected("ruler") } }
        C.ToolButton { objectName: "protractorToolButton"; iconName: "protractor"; label: qsTranslate("Scalar", "Transferidor"); selected: root.activeTool === "protractor"; onClicked: root.toolSelected("protractor") }
        C.ToolButton { id: compassButton;objectName: "compassToolButton"; iconName: "compass"; label: qsTranslate("Scalar", "Compasso · ajustes na barra superior"); selected: root.activeTool === "compass"; onClicked: { if(selected) root.geometryOptionsRequested(); else root.toolSelected("compass") } }
        C.ToolButton { objectName: "geometryMagnetButton"; iconName: "magnet"; label: qsTranslate("Scalar", "Ímã · encaixar instrumentos em extremidades e interseções"); selected: root.geometryMagnet; onClicked: root.magnetToggled() }
        C.IconButton { objectName: "recordConstructionButton"; implicitWidth: 36; implicitHeight: 36; iconName: root.recording ? "stop" : "video"; label: root.recording ? qsTranslate("Scalar", "Parar gravação dos passos") : root.hasRecording ? qsTranslate("Scalar", "Iniciar nova gravação e substituir os passos anteriores") : qsTranslate("Scalar", "Gravar os passos de uma construção"); selected: root.recording; enabled: root.recordingEnabled; onClicked: root.recordingRequested() }
        Rectangle { width: 1; height: Theme.xl; color: Theme.border }
        C.IconButton { iconName: "undo"; label: qsTranslate("Scalar", "Desfazer (Ctrl+Z)"); enabled: App.canUndo; onClicked: App.undo() }
        C.IconButton { iconName: "redo"; label: qsTranslate("Scalar", "Refazer (Ctrl+Shift+Z)"); enabled: App.canRedo; onClicked: App.redo() }
    }
    }
}
