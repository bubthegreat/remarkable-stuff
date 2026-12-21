import QtQuick
import Diagrams
import Kit

// The tools, and below them the shapes you use most. Select and Connect open a menu of their kinds; holding a shape
// opens one to pin it or take it off the bar.
Rectangle {
    id: bar
    required property Canvas canvas
    property bool shapesOpen: false
    signal moreShapes()
    signal flip()
    signal chosen(string style, real w, real h, string label)
    signal menuWanted(string which, real y, string style, bool pinned)     // y: where the button is, in the bar
    width: 116
    color: "white"
    MouseArea { anchors.fill: parent }
    RefreshMode { anchors.fill: parent; mode: "Animation" }                // a button answers at once
    ShapeLibrary { id: quick; group: "Quick" }
    function pin(style) { quick.togglePin(style); }
    function remove(style) { quick.remove(style); }

    Column {
        id: tools
        anchors { top: parent.top; topMargin: 8; horizontalCenter: parent.horizontalCenter }
        spacing: 2
        Tool { sign: "pen"; name: "Write"; on: canvas.tool === "write"; onClicked: canvas.tool = "write" }
        Tool { sign: "sketch"; name: "Sketch"; on: canvas.tool === "sketch"; visible: !canvas.closeUp; onClicked: canvas.tool = "sketch" }
        Tool { sign: "select"; name: "Select"; on: canvas.tool === "select"; visible: !canvas.closeUp; onClicked: { canvas.tool = "select"; bar.menuWanted("select", y + tools.y, "", false); } }
        Tool { sign: "connect"; name: "Connect"; on: canvas.tool === "connect"; visible: !canvas.closeUp; onClicked: { canvas.tool = "connect"; bar.menuWanted("connect", y + tools.y, "", false); } }
        Tool { sign: "erase"; name: "Erase"; on: canvas.tool === "erase"; onClicked: canvas.tool = "erase" }
        Item { width: 104; height: 14; visible: !canvas.closeUp; Rectangle { anchors.centerIn: parent; width: 84; height: 2; color: "#999999" } }
        Tool { sign: "more"; name: "Shapes"; visible: !canvas.closeUp; on: bar.shapesOpen || canvas.tool === "place"; onClicked: bar.moreShapes() }
    }
    ListView {
        id: list
        anchors { top: tools.bottom; topMargin: 4; bottom: side.top; bottomMargin: 4; horizontalCenter: parent.horizontalCenter }
        width: 104
        visible: !canvas.closeUp
        interactive: false
        clip: true
        model: quick
        delegate: Item {
            required property string shapeStyle
            required property real shapeWidth
            required property real shapeHeight
            required property string label
            required property bool pinned
            required property int index
            width: 104; height: 96
            visible: (index + 1) * height <= list.height                   // no half shapes
            ShapeIcon { anchors.centerIn: parent; width: 78; height: 74; shapeStyle: parent.shapeStyle; shapeWidth: parent.shapeWidth; shapeHeight: parent.shapeHeight }
            Rectangle { visible: parent.pinned; anchors { top: parent.top; right: parent.right; margins: 6 } width: 14; height: 14; radius: 7; color: "black" }
            MouseArea {
                anchors.fill: parent
                onClicked: bar.chosen(parent.shapeStyle, parent.shapeWidth, parent.shapeHeight, parent.label)
                onPressAndHold: bar.menuWanted("shape", parent.y + list.y - list.contentY, parent.shapeStyle, parent.pinned)
            }
        }
    }
    Item {
        id: side
        anchors { bottom: parent.bottom; bottomMargin: 8; horizontalCenter: parent.horizontalCenter }
        width: 104; height: 64
        Sign { anchors.centerIn: parent; width: 40; height: 40; name: "flip"; color: "#555555" }
        MouseArea { anchors.fill: parent; onClicked: bar.flip() }
    }
}
