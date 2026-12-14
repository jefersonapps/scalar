import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "." as C
import "../theme"
Flickable {
        property bool showHeading: true
        implicitHeight: form.implicitHeight
        contentHeight: form.implicitHeight + Theme.lg
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        boundsMovement: Flickable.StopAtBounds
        flickableDirection: Flickable.VerticalFlick
        pixelAligned: true
        ScrollBar.vertical: C.OverlayScrollBar { x: parent.width-width; y: 0; height: parent.height }
        ColumnLayout {
            id: form
            width: Math.min(parent.width - Theme.sm, 880)
            spacing: Theme.controlGap
            RowLayout {
                visible: showHeading
                Text { text: "Configurações"; color: Theme.text; font.pixelSize: Theme.heading; font.weight: Font.DemiBold; Layout.fillWidth: true }

            }
            Text { visible: showHeading; text: "Preferências salvas neste dispositivo para todos os quadros."; Layout.fillWidth: true; wrapMode: Text.WordWrap; color: Theme.secondary; font.pixelSize: Theme.body }
            Text { text: "Aparência do aplicativo"; Layout.topMargin: showHeading ? Theme.groupGap : 0; color: Theme.text; font.pixelSize: Theme.lg; font.weight: Font.DemiBold }
            ColumnLayout {
                Layout.fillWidth: true; spacing: Theme.sm
                RowLayout {
                    Layout.fillWidth: true
                    Text { text: "Tema"; color: Theme.text; font.pixelSize: Theme.body; Layout.fillWidth: true }
                    C.SegmentedControl {
                        Layout.preferredWidth: Theme.settingsSegmentWidth
                        options: ["Claro", "Escuro", "Sistema"]
                        currentIndex: App.theme === "Light" ? 0 : App.theme === "Dark" ? 1 : 2
                        onSelected: index => App.theme = ["Light", "Dark", "System"][index]
                    }
                }
                RowLayout {
                    Layout.fillWidth: true; Layout.preferredHeight: Theme.controlHeight
                    Text { text: "Reduzir efeitos visuais"; color: Theme.secondary; font.pixelSize: Theme.body; Layout.fillWidth: true }
                    Switch {
                        id: effects
                        checked: App.reducedEffects; onToggled: App.reducedEffects = checked
                        Accessible.name: "Reduzir efeitos visuais"
                        implicitWidth: Theme.touch; implicitHeight: Theme.controlHeight
                        indicator: Rectangle {
                            anchors.centerIn: parent; width: Theme.toggleWidth; height: Theme.toggleHeight; radius: height/2
                            color: effects.checked ? Theme.accent : Theme.border
                            Rectangle {
                                x: effects.checked ? parent.width-width-Theme.xs/2 : Theme.xs/2
                                y: Theme.xs/2; width: parent.height-Theme.xs; height: width; radius: width/2
                                color: effects.checked ? Theme.accentText : Theme.text
                                Behavior on x { NumberAnimation { duration: Theme.fast } }
                            }
                        }
                    }
                }
            }
            RowLayout {
                visible: App.toolbarBlurSupported
                Layout.fillWidth: true; Layout.preferredHeight: Theme.controlHeight
                Text { text: "Remover desfoque da barra de ferramentas"; color: Theme.secondary; font.pixelSize: Theme.body; Layout.fillWidth: true; wrapMode: Text.WordWrap }
                Switch {
                    id: toolbarBlur
                    objectName: "disableToolbarBlurSwitch"
                    checked: App.disableToolbarBlur
                    onToggled: App.disableToolbarBlur = checked
                    Accessible.name: "Remover desfoque da barra de ferramentas"
                    implicitWidth: Theme.touch; implicitHeight: Theme.controlHeight
                    indicator: Rectangle {
                        anchors.centerIn: parent; width: Theme.toggleWidth; height: Theme.toggleHeight; radius: height/2
                        color: toolbarBlur.checked ? Theme.accent : Theme.border
                        Rectangle {
                            x: toolbarBlur.checked ? parent.width-width-Theme.xs/2 : Theme.xs/2
                            y: Theme.xs/2; width: parent.height-Theme.xs; height: width; radius: width/2
                            color: toolbarBlur.checked ? Theme.accentText : Theme.text
                            Behavior on x { NumberAnimation { duration: Theme.fast } }
                        }
                    }
                }
            }
            Rectangle { Layout.fillWidth: true; implicitHeight: Theme.hairline; Layout.topMargin: Theme.xs; Layout.bottomMargin: Theme.xs; color: Theme.border }
            Text { text: "Escrita e instrumentos"; color: Theme.text; font.pixelSize: Theme.lg; font.weight: Font.DemiBold }
            C.ModernCheckBox {
                objectName: "shortenGuidedStrokeToggle"
                Layout.fillWidth: true
                text: "Encurtar traço ao voltar"
                checked: App.shortenGuidedStroke
                onToggled: App.shortenGuidedStroke=checked
            }
            Text { text: "Na régua ou no transferidor, volte sem levantar a ponta para apagar o trecho excedente. Vale para todos os quadros, com mouse ou stylus."; Layout.fillWidth: true; wrapMode: Text.WordWrap; color: Theme.secondary; font.pixelSize: Theme.caption }
            Rectangle { Layout.fillWidth: true; implicitHeight: Theme.hairline; Layout.topMargin: Theme.xs; Layout.bottomMargin: Theme.xs; color: Theme.border }
            ColumnLayout {
                Layout.fillWidth: true; spacing: Theme.sm
                RowLayout {
                    Layout.fillWidth: true
                    Text { text: "Reconhecimento de formas"; color: Theme.text; font.pixelSize: Theme.body; font.weight: Font.Medium; Layout.fillWidth: true }
                    C.SegmentedControl {
                        Layout.preferredWidth: Theme.settingsSegmentWidth
                        options: ["Desativado", "Ao segurar"]; currentIndex: App.recognitionEnabled ? 1 : 0
                        onSelected: index => App.recognitionEnabled = index === 1
                    }
                }
                Text {
                    objectName: "recognitionShiftHint"
                    text: "Desenhe e segure para reconhecer. Segure Shift para um contorno tracejado. Segure " + App.commands.describe("smoothCurve") + " enquanto desenha e mantenha a caneta parada para só suavizar a curva. Movimentos repetidos de pintura permanecem como traços."
                    Layout.fillWidth: true; wrapMode: Text.WordWrap; color: Theme.secondary; font.pixelSize: Theme.caption
                }
                RowLayout {
                    objectName: "recognitionDelayRow"
                    Layout.fillWidth: true
                    Layout.minimumHeight: Theme.touch
                    spacing: Theme.controlGap
                    Text { text: "Tempo de espera"; color: Theme.secondary; font.pixelSize: Theme.caption }
                    C.ModernSlider { objectName: "recognitionDelaySlider"; Layout.fillWidth: true; Layout.minimumHeight: Theme.touch; Layout.preferredHeight: Theme.touch; Layout.alignment: Qt.AlignVCenter; from: 250; to: 1500; stepSize: 50; value: App.holdDelay; onMoved: App.holdDelay = Math.round(value); enabled: App.recognitionEnabled }
                    Text { text: App.holdDelay + " ms"; color: Theme.text; font.pixelSize: Theme.caption; Layout.minimumWidth: Theme.touch }
                }
            }
            Rectangle { Layout.fillWidth: true; implicitHeight: Theme.hairline; Layout.topMargin: Theme.xs; Layout.bottomMargin: Theme.xs; color: Theme.border }
            Text { text: "Texto e equações"; color: Theme.text; font.pixelSize: Theme.lg; font.weight: Font.DemiBold }
            ColumnLayout {
                Layout.fillWidth: true; spacing: Theme.sm
                RowLayout {
                    Layout.fillWidth: true
                    Text { text: "Interpretar LaTeX"; color: Theme.text; font.pixelSize: Theme.body; font.weight: Font.Medium; Layout.fillWidth: true }
                    C.SegmentedControl {
                        objectName: "defaultLatexControl"
                        Layout.preferredWidth: Theme.settingsSegmentWidth
                        options: ["Desativado", "Ativado"]
                        currentIndex: App.defaultLatexEnabled ? 1 : 0
                        onSelected: index => App.defaultLatexEnabled = index === 1
                    }
                }
                Text {
                    text: "Padrão salvo para novas caixas de texto. Alterações na caixa valem durante a sessão do quadro, em todas as páginas.\nPara interpretar equações LaTeX, use um cifrão de cada lado da fórmula no texto ($x^2$), ou dois de cada lado para exibi-la em destaque ($$x^2$$)."
                    Layout.fillWidth: true; wrapMode: Text.WordWrap; color: Theme.secondary; font.pixelSize: Theme.caption
                }
            }
            Rectangle { Layout.fillWidth: true; implicitHeight: Theme.hairline; Layout.topMargin: Theme.xs; Layout.bottomMargin: Theme.xs; color: Theme.border }
            ColumnLayout {
                Layout.fillWidth: true; spacing: Theme.sm
                Text { text: "Padrões de novos quadros"; color: Theme.text; font.pixelSize: Theme.lg; font.weight: Font.DemiBold }
                RowLayout {
                    Layout.fillWidth: true; spacing: Theme.sm
                    Text { text: "Tamanho do papel"; Layout.fillWidth: true; color: Theme.text; font.pixelSize: Theme.body }
                    C.SelectField { Layout.preferredWidth: Theme.settingsSegmentWidth; model: ["A4", "Carta"]; currentIndex: App.defaultSize === "Carta" ? 1 : 0; onActivated: App.defaultSize = currentText; Accessible.name: "Tamanho padrão" }
                }
                RowLayout {
                    Layout.fillWidth: true
                    Text { text: "Orientação"; Layout.fillWidth: true; color: Theme.text; font.pixelSize: Theme.body }
                    C.SegmentedControl { Layout.preferredWidth: Theme.settingsSegmentWidth; options: ["Retrato", "Paisagem"]; currentIndex: App.defaultLandscape ? 1 : 0; onSelected: index => App.defaultLandscape = index === 1 }
                }
                RowLayout {
                    Layout.fillWidth: true
                    Text { text: "Fundo do quadro"; Layout.fillWidth: true; color: Theme.text; font.pixelSize: Theme.body }
                    C.SelectField { Layout.preferredWidth: Theme.settingsSegmentWidth; model: App.gridPresets.map(p => p.name); currentIndex: model.indexOf(App.defaultBackground); onActivated: App.defaultBackground = currentText; Accessible.name: "Grade padrão" }
                }
                Text { text: "Novos quadros: branco no tema claro e preto no escuro. Quadros salvos preservam sua cor."; Layout.fillWidth: true; wrapMode: Text.WordWrap; color: Theme.secondary; font.pixelSize: Theme.caption }
            }
        }
    }
