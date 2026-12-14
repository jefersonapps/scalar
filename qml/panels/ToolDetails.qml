import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../components" as C
import "../theme"

ScrollView {
    id: root
    objectName: "toolDetails"
    required property var canvas
    readonly property string tool: canvas.tool
    readonly property bool geometry: tool==="ruler" || tool==="compass" || tool==="protractor"
    readonly property bool shapes: ["line","circle","ellipse","triangle","rectangle"].indexOf(tool)>=0
    readonly property string lineStyle: shapes ? canvas.shapeLineStyle : canvas.penLineStyle
    readonly property string curveShortcut: App.commands.labels.smoothCurve
    readonly property bool hasOptions: ["pen","eraser","ruler","compass","protractor"].indexOf(tool)>=0
        || (["line","circle","ellipse","triangle","rectangle"].indexOf(tool)>=0 && canvas.shapeLineStyle!=="solid")
    contentWidth: availableWidth
    clip: true
    ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
    ColumnLayout {
        width: root.availableWidth; spacing: Theme.controlGap
        ColumnLayout {
            Layout.fillWidth: true; visible: root.tool==="pen"
            Text { text: "Pressão da caneta"; color: Theme.text; font.pixelSize: Theme.body; font.weight: Font.DemiBold }
            C.ModernSlider { objectName: "toolbarPressure"; Layout.fillWidth: true; from: .3; to: 3; value: root.canvas.pressureGamma; onMoved: root.canvas.pressureGamma=value }
            Text { text: "Ajuste como a espessura responde à pressão da caneta digital. Escolha a espessura e a cor na barra superior."; Layout.fillWidth: true; wrapMode: Text.WordWrap; color: Theme.secondary; font.pixelSize: Theme.caption }
            Text { text: root.curveShortcut==="Sem atalho" ? "Suavizar curvas à mão livre" : "Suavizar curvas · "+root.curveShortcut; color: Theme.text; font.pixelSize: Theme.body; font.weight: Font.DemiBold }
            Text { text: root.curveShortcut==="Sem atalho" ? "Defina um atalho para suavizar curvas com a caneta, sem convertê-las em formas geométricas." : "Mantenha "+root.curveShortcut+" pressionado enquanto desenha uma curva com a caneta. No final do traço, pare brevemente sem levantar a ponta e aguarde a suavização. Depois, levante a ponta e solte a tecla. A curva continua sendo um traço à mão livre, sem virar uma forma geométrica."; Layout.fillWidth: true; wrapMode: Text.WordWrap; color: Theme.secondary; font.pixelSize: Theme.caption }
            C.ModernCheckBox { objectName: "penShortenGuidedStrokeToggle"; Layout.fillWidth: true; text: "Encurtar traço ao voltar"; checked: App.shortenGuidedStroke; onToggled: App.shortenGuidedStroke=checked }
            Text { text: "Ao desenhar com a caneta apoiada na régua ou no transferidor, volte pelo traço sem levantar a ponta. O trecho percorrido na volta será apagado."; Layout.fillWidth: true; wrapMode: Text.WordWrap; color: Theme.secondary; font.pixelSize: Theme.caption }
        }
        ColumnLayout {
            visible: ["pen","compass","line","circle","ellipse","triangle","rectangle"].indexOf(root.tool)>=0
            Layout.fillWidth: true; spacing: Theme.controlGap
            Text { text: "Ajustes do traçado"; color: Theme.text; font.pixelSize: Theme.body; font.weight: Font.DemiBold }
            Text { visible: root.lineStyle==="solid"; text: "Na barra superior, abra o menu Contínuo e escolha Tracejado ou Pontilhado. Depois, ajuste aqui o comprimento dos traços e os intervalos."; Layout.fillWidth: true; wrapMode: Text.WordWrap; color: Theme.secondary; font.pixelSize: Theme.caption }
            Repeater {
                model: ["dashLength","gapLength","dotSpacing"]
                ColumnLayout {
                    id: setting
                    required property string modelData
                    visible: root.lineStyle==="dotted" ? modelData==="dotSpacing" : root.lineStyle==="dashed" && modelData!=="dotSpacing"
                    Layout.fillWidth: true
                    Text { text: setting.modelData==="dotSpacing" ? "Distância entre pontos (mm)" : setting.modelData==="dashLength" ? "Comprimento do traço (mm)" : "Intervalo entre traços (mm)"; color: Theme.secondary; font.pixelSize: Theme.caption }
                    C.Field { Layout.fillWidth: true; text: root.canvas[setting.modelData].toFixed(2); validator: DoubleValidator { bottom: .1; top: 100; locale: "C" } onEditingFinished: if(acceptableInput)root.canvas[setting.modelData]=Number(text) }
                }
            }
        }
        ColumnLayout {
            visible: root.tool==="ruler"; Layout.fillWidth: true
            Text { text: "Ajuste à régua"; color: Theme.text; font.pixelSize: Theme.body; font.weight: Font.DemiBold }
            C.ModernCheckBox { text: "Ajustar à borda"; checked: root.canvas.rulerSnap; onToggled: root.canvas.rulerSnap=checked }
            Text { text: "Distância de encaixe · "+root.canvas.rulerSnapDistance.toFixed(1)+" mm"; color: Theme.secondary; font.pixelSize: Theme.caption }
            C.ModernSlider { Layout.fillWidth: true; from: .5; to: 10; value: root.canvas.rulerSnapDistance; onMoved: root.canvas.rulerSnapDistance=value }
        }
        C.ModernCheckBox { objectName: "toolbarCompassMarkCenter"; visible: root.tool==="compass"; text: "Marcar centro"; checked: App.sessionCompassMarkCenter; onToggled: App.sessionCompassMarkCenter=checked }
        C.ActionButton { objectName: "toolbarDrawCompassCircle"; visible: root.tool==="compass"; Layout.fillWidth: true; text: "Traçar círculo"; onClicked: root.canvas.drawCompassCircle() }
        C.ModernCheckBox { objectName: "eraseShapesCheckBox"; visible: root.tool==="eraser"; text: "Apagar formas também"; checked: root.canvas.eraserShapes; onToggled: root.canvas.eraserShapes=checked }
        Text { visible: root.tool==="eraser"; text: "No quadro, mantenha Ctrl pressionado enquanto usa a borracha para apagar também trechos das formas. Mantenha Shift pressionado para restaurar trechos apagados nesta sessão."; Layout.fillWidth: true; wrapMode: Text.WordWrap; color: Theme.secondary; font.pixelSize: Theme.caption }
        C.ActionButton { visible: root.geometry; Layout.fillWidth: true; text: "Centralizar instrumento"; onClicked: root.canvas.centerGeometryTools() }
        C.ActionButton { visible: root.geometry; Layout.fillWidth: true; text: "Ocultar instrumento"; onClicked: {if(root.tool==="protractor")root.canvas.protractorVisible=false;else if(root.tool==="compass")root.canvas.compassVisible=false;else root.canvas.rulerVisible=false;root.canvas.tool="pen"} }
    }
}
