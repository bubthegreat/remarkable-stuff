import QtQuick
import Diagrams

// What can be done with the selected shape, connector or handwriting
Rectangle {
    id: bar
    required property Canvas canvas
    signal typeLabel()
    property int revision: 0                         // makes the buttons read the style again
    readonly property string kind: canvas.selected
    readonly property bool connector: kind === "connector"
    readonly property bool plain: kind === "shape" && !style("shape").startsWith("mxgraph.aws")
    function style(key) { revision; return canvas.styleOf(key); }
    width: row.width + 24; height: 104
    color: "white"; border.width: 2; radius: 12
    Connections { target: canvas; function onSelectionChanged() { bar.revision++; } }
    MouseArea { anchors.fill: parent }

    Row {
        id: row
        anchors.centerIn: parent
        spacing: 4
        Button { visible: bar.kind === "shape"; text: "Write up close"; onClicked: canvas.writeUpClose() }
        Button { visible: bar.kind === "shape" || bar.connector; text: "Type"; onClicked: bar.typeLabel() }
        Repeater {                                   // draw.io's usual fill and border pairs
            model: bar.plain ? [["#ffffff", "#000000"], ["#f5f5f5", "#666666"], ["#dae8fc", "#6c8ebf"], ["#d5e8d4", "#82b366"], ["#fff2cc", "#d6b656"], ["#f8cecc", "#b85450"]] : []
            Rectangle {
                required property var modelData
                width: 60; height: 84; color: "transparent"
                Rectangle { anchors.centerIn: parent; width: 48; height: 48; radius: 6; color: modelData[0]; border.color: modelData[1]; border.width: 4 }
                MouseArea { anchors.fill: parent; onClicked: canvas.fill(modelData[0], modelData[1]) }
            }
        }
        Button {
            visible: bar.plain
            readonly property bool clear: { bar.revision; return canvas.seeThrough(); }
            sign: clear ? "seethrough" : "solid"
            onClicked: canvas.setSeeThrough(!clear)
        }
        Button {
            readonly property bool start: (bar.style("startArrow") || "none") !== "none"
            readonly property bool end: bar.style("endArrow") !== "none"
            visible: bar.connector
            text: start && end ? "Arrows: both" : start ? "Arrow: start" : end ? "Arrow: end" : "No arrow"
            onClicked: canvas.style(start && end ? { startArrow: "none", endArrow: "none" } : start ? { startArrow: "block", startFill: "1", endArrow: "block", endFill: "1" }
                                  : end ? { startArrow: "block", startFill: "1", endArrow: "none" } : { startArrow: "none", endArrow: "block", endFill: "1" })
        }
        Button {
            visible: bar.connector
            text: bar.style("dashed") === "1" ? "Dashed" : "Solid"
            onClicked: canvas.style({ dashed: bar.style("dashed") === "1" ? "0" : "1" })
        }
        Button {
            readonly property bool square: bar.style("edgeStyle").length > 0 && bar.style("edgeStyle") !== "none"
            visible: bar.connector
            text: square ? "Corners" : "Straight"
            onClicked: canvas.style({ edgeStyle: square ? "none" : "orthogonalEdgeStyle" })
        }
        Button { visible: bar.kind !== "connector"; text: "Copy"; onClicked: canvas.duplicateSelected() }
        Button { sign: "front"; onClicked: canvas.raiseSelected(true) }
        Button { sign: "forward"; onClicked: canvas.stepSelected(true) }
        Button { sign: "backward"; onClicked: canvas.stepSelected(false) }
        Button { sign: "back"; onClicked: canvas.raiseSelected(false) }
        Button { text: "Delete"; onClicked: canvas.deleteSelected() }
    }
}
