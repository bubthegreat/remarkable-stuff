import QtQuick
import Diagrams

// A plain on-screen keyboard that types into `target`
Rectangle {
    id: keyboard
    property var target
    property bool shift: false
    property bool symbols: false
    signal done()
    height: 5 * 92 + 20
    color: "#eeeeee"
    MouseArea { anchors.fill: parent }
    RefreshMode { anchors.fill: parent; mode: "Animation" }
    readonly property var letters: ["1234567890", "qwertyuiop", "asdfghjkl-", "zxcvbnm,./"]
    readonly property var signs: ["1234567890", "!@#$%^&*()", "_+={}[]|\\:", ";\"'<>?~`€£"]
    function type(text) { target.insert(target.cursorPosition, text); if (shift) shift = false; }

    component Key: Rectangle {
        property string text
        property bool on: false
        signal pressed()
        height: 82; radius: 8; color: on ? "black" : "white"; border.width: 1
        Text { anchors.centerIn: parent; text: parent.text; font.pixelSize: 34; color: parent.on ? "white" : "black" }
        MouseArea { anchors.fill: parent; onClicked: parent.pressed() }
    }
    Column {
        anchors { top: parent.top; topMargin: 10; horizontalCenter: parent.horizontalCenter }
        spacing: 10
        Repeater {
            model: keyboard.symbols ? keyboard.signs : keyboard.letters
            Row {
                required property string modelData
                spacing: 10
                Repeater {
                    model: modelData.length
                    Key {
                        required property int index
                        readonly property string letter: parent.modelData.charAt(index)
                        width: (keyboard.width - 130) / 10
                        text: keyboard.shift ? letter.toUpperCase() : letter
                        onPressed: keyboard.type(text)
                    }
                }
            }
        }
        Row {
            spacing: 10
            Key { width: 170; text: "Shift"; on: keyboard.shift; onPressed: keyboard.shift = !keyboard.shift }
            Key { width: 130; text: keyboard.symbols ? "abc" : "#+="; onPressed: keyboard.symbols = !keyboard.symbols }
            Key { width: keyboard.width - 170 - 130 - 200 * 3 - 80; text: "Space"; onPressed: keyboard.type(" ") }
            Key { width: 200; text: "New line"; onPressed: keyboard.type("\n") }
            Key { width: 200; text: "Back"; onPressed: if (keyboard.target.cursorPosition > 0) keyboard.target.remove(keyboard.target.cursorPosition - 1, keyboard.target.cursorPosition) }
            Key { width: 200; text: "Done"; on: true; onPressed: keyboard.done() }
        }
    }
}
