import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../components" as C
import "../theme"
Item {
    id: root
    objectName: "penOptions"
    visible: false
    property var canvas
    readonly property bool marker: canvas && canvas.tool === "marker"
    readonly property bool colorDialogOpen: customColor.visible
    readonly property bool darkPage: App.pageColor.hslLightness < 0.5
    readonly property var inkColors: [darkPage ? Theme.inkNeutralOnDark : Theme.inkNeutralOnLight].concat(Theme.inkHues.map((h,i) => Qt.hsla(h,Theme.inkSaturations[i],darkPage ? Theme.inkLightnessOnDark[i] : Theme.inkLightnessOnLight[i],1)))
    property var previousInkColors: []
    onInkColorsChanged: {
        const previous=previousInkColors
        previousInkColors=inkColors.slice()
        if(!canvas || previous.length!==inkColors.length)return
        // Preset inks follow their swatch when the page changes. Custom inks
        // retain the exact color chosen by the user.
        for(const propertyName of ["penColor","markerColor"]){
            const custom=propertyName==="penColor" ? App.customPenColor : App.customMarkerColor
            if(Qt.colorEqual(canvas[propertyName],custom))continue
            if(propertyName==="penColor" && Qt.colorEqual(canvas.penColor,"#263345")){
                canvas.penColor=inkColors[0]
                continue
            }
            for(let i=0;i<previous.length;++i){
                if(Qt.colorEqual(canvas[propertyName],previous[i])){
                    canvas[propertyName]=inkColors[i]
                    break
                }
            }
        }
    }
    readonly property color currentColor: canvas ? (marker ? canvas.markerColor : canvas.penColor) : "#263345"
    readonly property color savedCustomColor: marker ? App.customMarkerColor : App.customPenColor
    readonly property var paletteColors: inkColors.concat([savedCustomColor])
    function setColor(value, commit = true) {
        if (!canvas) return
        if (marker) {
            canvas.markerColor = value
            if (commit && canvas.pdfTextSelected) canvas.highlightPdfSelection()
        } else canvas.penColor = value
    }
    function chooseCustomColor() { customColor.choose(currentColor) }
    function pickColor(index) { if(index>=0 && index<paletteColors.length)setColor(paletteColors[index]) }
    C.CustomColorDialog {
        id: customColor; objectName: "penColorDialog"
        // Anchor the color dialog to the window while this palette model stays hidden.
        parent: root.canvas ? root.canvas.Overlay.overlay : null
        onPreviewed: value => root.setColor(value, false)
        onChosen: value => {
            if(committed) {
                if(root.marker)App.customMarkerColor=value;else App.customPenColor=value
                root.setColor(root.savedCustomColor)
            } else root.setColor(value, false)
        }
    }
}
