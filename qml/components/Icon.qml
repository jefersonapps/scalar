import QtQuick
import QtQuick.Shapes
import "../theme"
Item {
    id: root
    property string name: "pen"
    property color color: Theme.text
    implicitWidth: Theme.icon
    implicitHeight: Theme.icon
    // The software Shape renderer needs an item-sized surface to respect
    // clipping when icons are inside a horizontally scrolling toolbar.
    layer.enabled: GraphicsInfo.api === GraphicsInfo.Software
    readonly property var paths: ({
        fragment: "M3 4.5 Q3 3 4.5 3 M7 3 H9 M12 3 H14 M17 3 H18 Q21 3 21 6 M21 9 V10 M3 8 V10 M3 13 V15 M3 18 Q3 21 6 21 M9 21 H10 M11.4 10.4 L21.8 14.3 Q22.6 14.6 21.8 15 L17.7 16.8 L15.9 21 Q15.5 21.8 15.2 21 L10.6 11.1 Q10.1 10 11.4 10.4 Z",
        textAlignLeft: "M3 5 H21 M3 10 H15 M3 15 H21 M3 20 H15",
        textAlignCenter: "M3 5 H21 M6 10 H18 M3 15 H21 M6 20 H18",
        textAlignRight: "M3 5 H21 M9 10 H21 M3 15 H21 M9 20 H21",
        textAlignJustify: "M3 5 H21 M3 10 H21 M3 15 H21 M3 20 H21",
        distributeHorizontal: "M3 3 V21 M21 3 V21 M9 6 H15 V18 H9 Z M3 12 H9 M15 12 H21 M5 10 L3 12 L5 14 M7 10 L9 12 L7 14 M17 10 L15 12 L17 14 M19 10 L21 12 L19 14",
        distributeVertical: "M3 3 H21 M3 21 H21 M6 9 H18 V15 H6 Z M12 3 V9 M12 15 V21 M10 5 L12 3 L14 5 M10 7 L12 9 L14 7 M10 17 L12 15 L14 17 M10 19 L12 21 L14 19",
        alignLeft: "M3 3 V21 M7 5 H20 V10 H7 Z M7 14 H16 V19 H7 Z",
        alignHCenter: "M12 2 V22 M4 5 H20 V10 H4 Z M7 14 H17 V19 H7 Z",
        alignRight: "M21 3 V21 M4 5 H17 V10 H4 Z M8 14 H17 V19 H8 Z",
        alignTop: "M3 3 H21 M5 7 H10 V20 H5 Z M14 7 H19 V16 H14 Z",
        alignVCenter: "M2 12 H22 M5 4 H10 V20 H5 Z M14 7 H19 V17 H14 Z",
        alignBottom: "M3 21 H21 M5 4 H10 V17 H5 Z M14 8 H19 V17 H14 Z",
        crop: "M7 2 V15 Q7 17 9 17 H22 M2 7 H15 Q17 7 17 9 V22 M10 14 L21 3",
        lock: "M7 10 V7 A5 5 0 0 1 17 7 V10 M5 10 H19 V21 H5 Z M12 14 V17",
        unlock: "M7 10 V7 A5 5 0 0 1 17 7 M5 10 H19 V21 H5 Z M12 14 V17",
        video: "M15 8 L22 4 V20 L15 16 M4 5 H13 Q15 5 15 7 V17 Q15 19 13 19 H4 Q2 19 2 17 V7 Q2 5 4 5 Z",
        deleteStep: "M4 7 H20 M9 7 V4 H15 V7 M6 7 L7 21 H17 L18 7 M10 11 V17 M14 11 V17",
        record: "M20 12 A8 8 0 1 1 4 12 A8 8 0 1 1 20 12 M16 12 A4 4 0 1 1 8 12 A4 4 0 1 1 16 12",
        play: "M8 4 L20 12 L8 20 Z",
        pause: "M8 5 V19 M16 5 V19",
        stop: "M5 5 H19 V19 H5 Z",
        previousStep: "M5 4 V20 M19 4 L7 12 L19 20 Z",
        nextStep: "M19 4 V20 M5 4 L17 12 L5 20 Z",
        bold: "M7 4 H13 A4 4 0 0 1 13 12 H7 V4 M7 12 H14 A4 4 0 0 1 14 20 H7 V12",
        italic: "M10 4 H20 M4 20 H14 M15 4 L9 20",
        magnet: "M4 4 H9 V13 A3 3 0 0 0 15 13 V4 H20 V13 A8 8 0 0 1 4 13 Z M4 8 H9 M15 8 H20",
        home: "M3 10 L12 3 L21 10 M5 9 V21 H10 V15 H14 V21 H19 V9",
        planet: "M21 12 A9 9 0 1 1 3 12 A9 9 0 1 1 21 12 M3 12 H21 M12 3 C6.7 7 6.7 17 12 21 C17.3 17 17.3 7 12 3",
        search: "M18 18 L22 22 M19 11 A8 8 0 1 1 3 11 A8 8 0 1 1 19 11",
        protractor: "M2 19 A10 10 0 0 1 22 19 Z M12 9 V12 M5 12 L7 14 M19 12 L17 14 M2.8 15 L5.3 16 M21.2 15 L18.7 16 M9 19 A3 3 0 0 1 15 19 M12 17 V21",
        ruler: "M4 7 H20 Q22 7 22 9 V16 Q22 18 20 18 H4 Q2 18 2 16 V9 Q2 7 4 7 Z M6 7 V12 M10 7 V10 M14 7 V12 M18 7 V10",
        compass: "M12 3 V6 M8 21 L12 7 L18 21 M12 7 A2 2 0 1 1 12 3 A2 2 0 1 1 12 7 M7 17 H17 M6 21 H9",
        rotate: "M4 9 A8 8 0 1 1 4 16 M4 3 V9 H10",
        flipVertical: "M3 12 H21 M12 3 V9 M8 6 L12 2 L16 6 M12 15 V21 M8 18 L12 22 L16 18",
        resize: "M3 12 H21 M7 8 L3 12 L7 16 M17 8 L21 12 L17 16",
        export: "M12 15 V3 M7 8 L12 3 L17 8 M4 14 V19 Q4 21 6 21 H18 Q20 21 20 19 V14",
        import: "M12 3 V15 M7 10 L12 15 L17 10 M4 16 V19 Q4 21 6 21 H18 Q20 21 20 19 V16",
        palette: "M12 3 A9 9 0 1 0 12 21 H14 Q17 21 16 18 Q15 16 18 15 Q22 14 21 10 Q20 3 12 3 Z M7 9 H7.01 M10 6 H10.01 M15 6 H15.01 M18 10 H18.01",
        text: "M4 5 V3 H20 V5 M12 3 V21 M8 21 H16",
        background: "M4 4 H20 V20 H4 Z M9 4 V20 M15 4 V20 M4 9 H20 M4 15 H20",
        eraser: "M4 13 L13 4 Q15 2 17 4 L21 8 Q23 10 21 12 L12 21 H7 L3 17 Q2 15 4 13 Z M8 9 L16 17 M12 21 H22",
        image: "M5 3 H19 Q21 3 21 5 V19 Q21 21 19 21 H5 Q3 21 3 19 V5 Q3 3 5 3 Z M3 16 L8 11 Q9 10 10 11 L14 15 L16 13 Q17 12 18 13 L21 16 M17 7 A1 1 0 1 1 15 7 A1 1 0 1 1 17 7",
        select: "M5 3 Q4 2 4 4 V19 Q4 20 5 19 L9 15 L12 21 Q13 22 14 21 L15 20 Q16 19 15 18 L12 13 L19 12 Q21 12 19 11 Z",
        shapes: "M11 6 A4 4 0 1 1 3 6 A4 4 0 1 1 11 6 M15 10 H20 Q22 10 22 12 V19 Q22 21 20 21 H15 Q13 21 13 19 V12 Q13 10 15 10 Z M6 13 L11 21 H1 Z",
        trash: "M4 6 H20 M9 6 V4 Q9 3 10 3 H14 Q15 3 15 4 V6 M6 6 L7 19 Q7 21 9 21 H15 Q17 21 17 19 L18 6 M10 10 V17 M14 10 V17",
        duplicate: "M10 8 H19 Q21 8 21 10 V19 Q21 21 19 21 H10 Q8 21 8 19 V10 Q8 8 10 8 Z M5 16 Q3 16 3 14 V5 Q3 3 5 3 H14 Q16 3 16 5",
        layerUp: "M3 13 L10 17 L17 13 M3 18 L10 22 L17 18 M3 8 L10 4 L17 8 L10 12 Z M20 11 V2 M17 5 L20 2 L23 5",
        layerDown: "M3 13 L10 17 L17 13 M3 18 L10 22 L17 18 M3 8 L10 4 L17 8 L10 12 Z M20 2 V11 M17 8 L20 11 L23 8",
        pen: "M4 20 L5 15 L16 4 Q18 2 20 4 Q22 6 20 8 L9 19 Z M14 6 L18 10 M5 15 L9 19",
        marker: "M7 15 L4 18 V21 H9 L12 18 M7 15 L15 3 Q16 2 18 3 L22 6 Q23 7 22 9 L12 18 Z M12 7 L19 12 M2 22 H14",
        hand: "M8 11 L8 4 Q8 2 10 2 Q12 2 12 4 L12 11 M12 7 Q12 5 14 5 Q16 5 16 7 L16 12 M16 8 Q16 6 18 6 Q20 6 20 8 L20 15 Q20 22 13 22 Q9 22 7 18 L3 12 Q2 10 4 9 Q5 9 8 12",
        undo: "M8 5 L3 10 L8 15 M3 10 L15 10 Q21 10 21 16 L21 19",
        redo: "M16 5 L21 10 L16 15 M21 10 L9 10 Q3 10 3 16 L3 19",
        plus: "M12 4 L12 20 M4 12 L20 12",
        minus: "M4 12 L20 12",
        back: "M14 5 L7 12 L14 19",
        forward: "M10 5 L17 12 L10 19",
        folder: "M3 8 V6 Q3 4 5 4 H9 Q10 4 11 5 L13 7 H19 Q21 7 21 9 V18 Q21 20 19 20 H5 Q3 20 3 18 Z",
        save: "M5 3 H17 Q18 3 19 4 L21 6 V19 Q21 21 19 21 H5 Q3 21 3 19 V5 Q3 3 5 3 Z M7 3 V8 Q7 9 8 9 H16 Q17 9 17 8 V3 M7 21 V15 Q7 14 8 14 H16 Q17 14 17 15 V21",
        settings: "M19.04 8.70 Q19.21 9.02 19.31 9.36 L19.52 10.04 Q19.63 10.38 20.25 10.43 L21.48 10.53 Q22.10 10.58 22.10 11.29 L22.10 12.71 Q22.10 13.42 21.48 13.47 L20.25 13.57 Q19.63 13.62 19.52 13.96 L19.31 14.64 Q19.21 14.98 19.04 15.30 L18.71 15.93 Q18.54 16.25 18.94 16.72 L19.74 17.67 Q20.15 18.14 19.64 18.64 L18.64 19.64 Q18.14 20.15 17.67 19.74 L16.72 18.94 Q16.25 18.54 15.93 18.71 L15.30 19.04 Q14.98 19.21 14.64 19.31 L13.96 19.52 Q13.62 19.63 13.57 20.25 L13.47 21.48 Q13.42 22.10 12.71 22.10 L11.29 22.10 Q10.58 22.10 10.53 21.48 L10.43 20.25 Q10.38 19.63 10.04 19.52 L9.36 19.31 Q9.02 19.21 8.70 19.04 L8.07 18.71 Q7.75 18.54 7.28 18.94 L6.33 19.74 Q5.86 20.15 5.36 19.64 L4.36 18.64 Q3.85 18.14 4.26 17.67 L5.06 16.72 Q5.46 16.25 5.29 15.93 L4.96 15.30 Q4.79 14.98 4.69 14.64 L4.48 13.96 Q4.37 13.62 3.75 13.57 L2.52 13.47 Q1.90 13.42 1.90 12.71 L1.90 11.29 Q1.90 10.58 2.52 10.53 L3.75 10.43 Q4.37 10.38 4.48 10.04 L4.69 9.36 Q4.79 9.02 4.96 8.70 L5.29 8.07 Q5.46 7.75 5.06 7.28 L4.26 6.33 Q3.85 5.86 4.36 5.36 L5.36 4.36 Q5.86 3.85 6.33 4.26 L7.28 5.06 Q7.75 5.46 8.07 5.29 L8.70 4.96 Q9.02 4.79 9.36 4.69 L10.04 4.48 Q10.38 4.37 10.43 3.75 L10.53 2.52 Q10.58 1.90 11.29 1.90 L12.71 1.90 Q13.42 1.90 13.47 2.52 L13.57 3.75 Q13.62 4.37 13.96 4.48 L14.64 4.69 Q14.98 4.79 15.30 4.96 L15.93 5.29 Q16.25 5.46 16.72 5.06 L17.67 4.26 Q18.14 3.85 18.64 4.36 L19.64 5.36 Q20.15 5.86 19.74 6.33 L18.94 7.28 Q18.54 7.75 18.71 8.07 Z M15.2 12 A3.2 3.2 0 1 1 8.8 12 A3.2 3.2 0 1 1 15.2 12",
        fit: "M3 9 L3 3 L9 3 M15 3 L21 3 L21 9 M21 15 L21 21 L15 21 M9 21 L3 21 L3 15",
        fullScreen: "M3 9 V3 H9 M3 3 L9 9 M15 3 H21 V9 M21 3 L15 9 M21 15 V21 H15 M21 21 L15 15 M9 21 H3 V15 M3 21 L9 15",
        restoreScreen: "M3 3 L9 9 M3 9 H9 V3 M21 3 L15 9 M15 3 V9 H21 M21 21 L15 15 M21 15 H15 V21 M3 21 L9 15 M9 21 V15 H3",
        close: "M5 5 L19 19 M19 5 L5 19",
        windowMaximize: "M4 4 H20 V20 H4 Z",
        windowRestore: "M4 8 H16 V20 H4 Z M8 8 V4 H20 V16 H16",
        check: "M4 12 L9 17 L20 6",
        progressRing: "M12 3 A9 9 0 1 1 3 12",
        arrow: "M4 12 L20 12 M14 6 L20 12 L14 18",
        page: "M6 3 H14 L20 9 V19 Q20 21 18 21 H6 Q4 21 4 19 V5 Q4 3 6 3 Z M14 3 V7 Q14 9 16 9 H20 M8 13 H16 M8 17 H14",
        pages: "M7 6 H18 Q20 6 20 8 V20 Q20 22 18 22 H7 Q5 22 5 20 V8 Q5 6 7 6 Z M2 17 V4 Q2 2 4 2 H15 M9 11 H16 M9 15 H16",
        pageAdd: "M6 3 H14 L20 9 V19 Q20 21 18 21 H6 Q4 21 4 19 V5 Q4 3 6 3 Z M14 3 V7 Q14 9 16 9 H20 M12 12 V18 M9 15 H15",
        pdfImport: "M6 3 H14 L20 9 V19 Q20 21 18 21 H6 Q4 21 4 19 V5 Q4 3 6 3 Z M14 3 V7 Q14 9 16 9 H20 M12 11 V18 M9 15 L12 18 L15 15",
        pdfExport: "M6 3 H14 L20 9 V19 Q20 21 18 21 H6 Q4 21 4 19 V5 Q4 3 6 3 Z M14 3 V7 Q14 9 16 9 H20 M12 18 V11 M9 14 L12 11 L15 14",
        chevron: "M6 9 L12 15 L18 9",
        line: "M4 19 L20 5",
        circle: "M21 12 A9 9 0 1 1 3 12 A9 9 0 1 1 21 12",
        ellipse: "M22 12 A10 7 0 1 1 2 12 A10 7 0 1 1 22 12",
        rectangle: "M5 4 H19 Q21 4 21 6 V18 Q21 20 19 20 H5 Q3 20 3 18 V6 Q3 4 5 4 Z",
        triangle: "M11 4 Q12 2 13 4 L22 19 Q23 21 21 21 H3 Q1 21 2 19 Z",
        moon: "M20 15 A9 9 0 1 1 9 3 A8 8 0 0 0 20 15"
    })
    // Hidden controls do not need a shape node. Recreate it on reveal to avoid
    // stale software Shape renderer paths when contextual controls change.
    Loader {
        anchors.centerIn: parent
        active: root.visible
        sourceComponent: Shape {
        width: 24; height: 24
        anchors.centerIn: parent
        scale: Math.min(root.width, root.height) / 24
        ShapePath {
            strokeColor: root.color
            strokeWidth: root.name==="bold" ? 2.6 : root.name==="italic" ? 2 : Theme.iconStroke
            fillColor: "transparent"
            capStyle: ShapePath.RoundCap
            joinStyle: ShapePath.RoundJoin
            PathSvg { path: root.paths[root.name] || root.paths.page }
        }
    }
    }
}
