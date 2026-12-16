import QtQuick
import "../theme"
Row {
    id: root
    property int alignment: 0
    signal picked(int value)
    spacing: 2
    Repeater {
        model: [
            {key:"left",icon:"textAlignLeft",label:qsTranslate("Scalar", "Alinhar à esquerda")},
            {key:"center",icon:"textAlignCenter",label:qsTranslate("Scalar", "Centralizar")},
            {key:"right",icon:"textAlignRight",label:qsTranslate("Scalar", "Alinhar à direita")},
            {key:"justify",icon:"textAlignJustify",label:qsTranslate("Scalar", "Justificar")}
        ]
        IconButton {
            required property var modelData
            required property int index
            objectName: root.objectName+"_"+modelData.key
            implicitWidth: 32; implicitHeight: 32
            compact: true
            iconName: modelData.icon; label: modelData.label
            focusPolicy: Qt.NoFocus
            selected: root.alignment===index
            Accessible.role: Accessible.RadioButton
            Accessible.checkable: true
            Accessible.checked: selected
            onClicked: root.picked(index)
        }
    }
}
