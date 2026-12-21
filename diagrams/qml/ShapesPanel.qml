import QtQuick
import Diagrams
import Kit

Rectangle {
    id: panel
    signal chosen(string style, real w, real h, string label)
    signal closed()
    height: keyboard.visible ? 1500 : 1180
    color: "white"
    Rectangle { width: parent.width; height: 3; color: "black" }
    MouseArea { anchors.fill: parent }
    ShapeLibrary { id: library }
    function choose(style, w, h, label) {            // values, not the list item: clearing the search removes that
        library.used(style);
        searchText.text = "";
        chosen(style, w, h, label);
    }
    onVisibleChanged: if (!visible) keyboard.visible = false

    Rectangle {
        id: search
        anchors { top: parent.top; topMargin: 18; left: parent.left; leftMargin: 20; right: close.left; rightMargin: 20 }
        height: 80; border.width: 2; radius: 10
        TextInput {
            id: searchText
            anchors { fill: parent; leftMargin: 20; rightMargin: 20 }
            verticalAlignment: TextInput.AlignVCenter
            font.pixelSize: 32
            onTextChanged: library.search = text
        }
        Text { visible: searchText.text === ""; anchors { left: parent.left; leftMargin: 20; verticalCenter: parent.verticalCenter } text: "Search, for example lambda, s3 or queue"; color: "#777777"; font.pixelSize: 32 }
        MouseArea { anchors.fill: parent; onClicked: { keyboard.visible = true; searchText.forceActiveFocus(); } }
    }
    Button { id: close; anchors { top: parent.top; topMargin: 16; right: parent.right; rightMargin: 16 } text: "Close"; onClicked: { searchText.text = ""; panel.closed(); } }

    ListView {
        id: groupList
        anchors { top: search.bottom; topMargin: 16; left: parent.left; leftMargin: 20; bottom: keyboard.visible ? keyboard.top : parent.bottom }
        width: 420
        clip: true
        model: library.groups
        boundsBehavior: Flickable.StopAtBounds
        delegate: Rectangle {
            required property string modelData
            readonly property bool current: library.group === modelData && library.search === ""
            width: groupList.width - 40; height: 66
            color: current ? "black" : "white"; radius: 8
            Text { anchors { verticalCenter: parent.verticalCenter; left: parent.left; leftMargin: 14; right: parent.right } elide: Text.ElideRight; text: modelData; font.pixelSize: 27; color: current ? "white" : "black" }
            MouseArea { anchors.fill: parent; onClicked: { searchText.text = ""; library.group = modelData; grid.positionViewAtBeginning(); } }
        }
    }
    GridView {
        id: grid
        anchors { top: groupList.top; left: groupList.right; leftMargin: 20; right: parent.right; rightMargin: 10; bottom: groupList.bottom }
        cellWidth: Math.floor((width - 44) / 6); cellHeight: 190
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        model: library
        delegate: Item {
            required property string name
            required property string shapeStyle
            required property real shapeWidth
            required property real shapeHeight
            required property string label
            width: grid.cellWidth; height: grid.cellHeight
            ShapeIcon { anchors { top: parent.top; topMargin: 8; horizontalCenter: parent.horizontalCenter } width: 110; height: 100; shapeStyle: parent.shapeStyle; shapeWidth: parent.shapeWidth; shapeHeight: parent.shapeHeight }
            Text { anchors { top: parent.top; topMargin: 114; left: parent.left; right: parent.right; margins: 4 } horizontalAlignment: Text.AlignHCenter; wrapMode: Text.Wrap; maximumLineCount: 2; elide: Text.ElideRight; text: parent.name; font.pixelSize: 21 }
            MouseArea { anchors.fill: parent; onClicked: panel.choose(parent.shapeStyle, parent.shapeWidth, parent.shapeHeight, parent.label) }
        }
        Text { anchors.centerIn: parent; visible: grid.count === 0; font.pixelSize: 30; color: "#555555"; text: library.search !== "" ? "No shape with that name" : "Shapes you use will be here" }
    }
    Scroller { list: groupList }
    Scroller { list: grid }
    Keyboard { id: keyboard; visible: false; anchors { left: parent.left; right: parent.right; bottom: parent.bottom } target: searchText; lines: false; onDone: visible = false }
}
