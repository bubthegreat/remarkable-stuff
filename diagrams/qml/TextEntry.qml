import QtQuick
import Diagrams
import Kit

// Asks for a text
Rectangle {
    id: entry
    property var finish
    property bool lines
    height: 920
    color: "white"
    Rectangle { width: parent.width; height: 3; color: "black" }
    MouseArea { anchors.fill: parent }
    function ask(title, text, severalLines, then) {
        heading.text = title; input.text = text; lines = severalLines; finish = then;
        visible = true; input.forceActiveFocus(); input.cursorPosition = input.length;
    }
    function done() { visible = false; finish(lines ? input.text : input.text.replace(/\n/g, " ").trim()); }
    Text { id: heading; anchors { left: parent.left; leftMargin: 24; verticalCenter: cancel.verticalCenter } font.pixelSize: 32 }
    Button { id: cancel; anchors { top: parent.top; topMargin: 14; right: parent.right; rightMargin: 16 } text: "Cancel"; onClicked: entry.visible = false }
    Rectangle {
        anchors { top: cancel.bottom; topMargin: 10; left: parent.left; right: parent.right; margins: 20; bottom: keyboard.top; bottomMargin: 14 }
        border.width: 2; radius: 10; clip: true
        RefreshMode { anchors.fill: parent; mode: "Animation" }       // a letter shows at once, as on the keys
        TextEdit { id: input; anchors { fill: parent; margins: 16 } font.pixelSize: 34; wrapMode: TextEdit.Wrap; textFormat: TextEdit.PlainText }
    }
    Keyboard { id: keyboard; anchors { left: parent.left; right: parent.right; bottom: parent.bottom } target: input; lines: entry.lines; onDone: entry.done() }
}
