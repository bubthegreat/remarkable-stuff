import QtQuick
import Kit

// An on-screen keyboard laid out like the reader's own, which other programs cannot use: letters, 123, and #+=.
// Keys act when pressed, not when let go, and nothing about them changes on screen: the letter typed is the answer.
Rectangle {
    id: keyboard
    property var target
    property bool lines: true          // Enter starts a new line; otherwise it means Done
    property bool shift: false
    property int page: 0               // 0 letters, 1 numbers, 2 signs
    signal done()
    color: "black"
    height: strip + 4 * row + 26
    readonly property real strip: 94
    readonly property real row: 124
    readonly property real side: width * 85 / 1620
    readonly property real unit: (width - 2 * side) / 10
    MouseArea { anchors.fill: parent }
    RefreshMode { anchors.fill: parent; mode: "Animation" }
    readonly property var pages: [
        ["qwertyuiop", "asdfghjkl", "zxcvbnm"],
        ["1234567890", "-/:;()$&@\"", "?!'"],
        ["[]{}#%^*+=", "_\\|~<>€£¥•", "¿¡'"]]
    readonly property var rows: pages[page]
    function type(text) { target.insert(target.cursorPosition, text); shift = false; }
    function erase() { if (target.cursorPosition > 0) target.remove(target.cursorPosition - 1, target.cursorPosition); }
    function enter() { if (lines) type("\n"); else done(); }

    component Key: Item {
        id: key
        property string text
        property bool boxed: false     // drawn as a box, as the reader draws space and Enter
        property bool on: false
        property real column           // left edge, in key widths from the left margin
        property real span: 1
        property int size: 40          // the arrows come from a fallback font, which draws them small
        property int line              // 0 is the top row
        signal pressed()
        signal letGo()
        x: keyboard.side + column * keyboard.unit; y: keyboard.strip + line * keyboard.row
        width: span * keyboard.unit; height: keyboard.row
        Rectangle {
            anchors { fill: parent; topMargin: 10; bottomMargin: 10; leftMargin: 4; rightMargin: 4 }
            color: key.on ? "white" : "black"; border.color: "white"; border.width: key.boxed || key.on ? 2 : 0
        }
        Text { anchors.centerIn: parent; text: key.text; font.pixelSize: key.size; color: key.on ? "black" : "white" }
        MouseArea { anchors.fill: parent; onPressed: key.pressed(); onReleased: key.letGo(); onCanceled: key.letGo() }
    }

    Text {
        anchors { right: parent.right; rightMargin: keyboard.side; verticalCenter: parent.top; verticalCenterOffset: keyboard.strip / 2 + 4 }
        visible: keyboard.lines; text: "Done"; font.pixelSize: 32; font.bold: true; color: "white"     // for one line, Enter is Done
        MouseArea { anchors { fill: parent; margins: -24 } onPressed: keyboard.done() }
    }
    Repeater {
        model: 3
        Repeater {
            id: letters
            required property int index
            readonly property string keys: keyboard.rows[index]
            // As in the reader: the second row of letters sits half a key in, the third row is centred
            readonly property real start: keyboard.page === 0 && index === 1 ? 0.5 : index === 2 ? (10 - keys.length) / 2 : 0
            model: keys.length
            Key {
                required property int index
                readonly property string sign: letters.keys.charAt(index)
                line: letters.index; column: letters.start + index
                text: keyboard.shift ? sign.toUpperCase() : sign
                onPressed: keyboard.type(text)
            }
        }
    }
    Key {
        line: 2; column: 0
        text: keyboard.page === 0 ? "⇧" : keyboard.page === 1 ? "#+=" : "123"
        on: keyboard.page === 0 ? keyboard.shift : keyboard.page === 2
        onPressed: if (keyboard.page === 0) keyboard.shift = !keyboard.shift; else keyboard.page = 3 - keyboard.page
    }
    Key {
        id: back
        line: 2; column: 9; text: "⇦"; size: 72        // the font has no ⌫
        onPressed: { keyboard.erase(); held.interval = 500; held.start(); }
        onLetGo: held.stop()
        Timer { id: held; repeat: true; onTriggered: { keyboard.erase(); interval = 90; } }    // held down, it keeps erasing
    }
    // The reader has a language key left of 123; this one has a single layout and leaves the place empty
    Key { line: 3; column: 0.5; text: keyboard.page === 0 ? "123" : "abc"; onPressed: { keyboard.page = keyboard.page === 0 ? 1 : 0; keyboard.shift = false; } }
    Key { line: 3; column: 1.5; text: ","; onPressed: keyboard.type(",") }
    Key { line: 3; column: 2.5; span: 5; boxed: true; onPressed: keyboard.type(" ") }
    Key { line: 3; column: 7.5; text: "."; onPressed: keyboard.type(".") }
    Key { line: 3; column: 8.5; span: 2; boxed: true; text: "⏎"; size: 64; onPressed: keyboard.enter() }
}
