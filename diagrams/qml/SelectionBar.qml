import QtQuick
import Diagrams

// What can be done with the selected shape, connector or handwriting
Rectangle {
    id: bar
    required property Canvas canvas
    signal typeLabel()
    signal menuWanted(string which, var items, string current, real x, real y)   // a list above the button
    property int revision: 0                         // makes the buttons read the style again
    readonly property string kind: canvas.selected
    readonly property bool connector: kind === "connector"
    readonly property bool locked: canvas.locked
    readonly property bool group: canvas.group
    readonly property bool plain: kind === "shape" && !group && !locked && !style("shape").startsWith("mxgraph.aws")
    readonly property bool editable: !locked && (kind === "shape" && !group || connector)
    function ask(button, which, items, current) { const p = button.mapToItem(null, button.width / 2, 0); menuWanted(which, items, current, p.x, p.y); }
    function style(key) { return revision >= 0 ? canvas.styleOf(key) : ""; }      // read again when revision changes
    width: row.width + 24; height: 104
    color: "white"; border.width: 2; radius: 12
    Connections { target: canvas; function onSelectionChanged() { bar.revision++; } function onChanged() { bar.revision++; } }
    MouseArea { anchors.fill: parent }

    Row {
        id: row
        anchors.centerIn: parent
        spacing: 4
        Button { visible: bar.kind === "shape" && bar.editable; text: "Write up close"; onClicked: canvas.writeUpClose() }
        Button { visible: bar.editable; text: "Type"; onClicked: bar.typeLabel() }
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
            readonly property bool clear: bar.revision >= 0 && canvas.seeThrough()
            sign: clear ? "seethrough" : "solid"
            onClicked: canvas.setSeeThrough(!clear)
        }
        Button {
            readonly property bool start: (bar.style("startArrow") || "none") !== "none"
            readonly property bool end: bar.style("endArrow") !== "none"
            visible: bar.connector && !bar.locked
            text: start && end ? "Arrows: both" : start ? "Arrow: start" : end ? "Arrow: end" : "No arrow"
            onClicked: canvas.style(start && end ? { startArrow: "none", endArrow: "none" } : start ? { startArrow: "block", startFill: "1", endArrow: "block", endFill: "1" }
                                  : end ? { startArrow: "block", startFill: "1", endArrow: "none" } : { startArrow: "none", endArrow: "block", endFill: "1" })
        }
        Button {
            visible: bar.connector && !bar.locked
            text: bar.style("dashed") === "1" ? "Dashed" : "Solid"
            onClicked: canvas.style({ dashed: bar.style("dashed") === "1" ? "0" : "1" })
        }
        Button {
            readonly property bool square: bar.style("edgeStyle").length > 0 && bar.style("edgeStyle") !== "none"
            visible: bar.connector && !bar.locked
            text: square ? "Corners" : "Straight"
            onClicked: canvas.style({ edgeStyle: square ? "none" : "orthogonalEdgeStyle" })
        }
        Button {                                     // draw.io's fontSize; 12 when it has none
            visible: !bar.locked && (bar.editable || bar.kind === "several")
            id: textButton
            text: "Text"
            onClicked: bar.ask(textButton, "text", [{text: "Small", value: "10"}, {text: "Normal", value: "12"}, {text: "Large", value: "16"}, {text: "Larger", value: "20"}, {text: "Huge", value: "28"}], bar.style("fontSize") || "12")
        }
        Button {
            visible: !bar.locked && (bar.editable || bar.kind === "several")
            id: lineButton
            text: "Line"
            onClicked: bar.ask(lineButton, "line", [{text: "Thin", value: "1"}, {text: "Medium", value: "2"}, {text: "Thick", value: "3"}, {text: "Thicker", value: "5"}], bar.style("strokeWidth") || "1")
        }
        Button { visible: bar.kind !== "connector" && !bar.locked; text: "Copy"; onClicked: canvas.duplicateSelected() }
        Button {
            visible: !bar.locked
            id: arrangeButton
            text: "Arrange"
            onClicked: bar.ask(arrangeButton, "arrange", [{text: "To the front", value: "front"}, {text: "Forward", value: "forward"}, {text: "Backward", value: "backward"}, {text: "To the back", value: "back"}]
                .concat(bar.kind === "several" ? [{text: "Group", value: "group"}] : bar.group ? [{text: "Ungroup", value: "ungroup"}] : [])
                .concat([{text: "Lock in place", value: "lock"}]), "")
        }
        Button { visible: !bar.locked; text: "Delete"; onClicked: canvas.deleteSelected() }
        Button { visible: bar.locked; text: "Unlock"; onClicked: canvas.setLocked(false) }
    }
}
