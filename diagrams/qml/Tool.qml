import QtQuick
import Diagrams

// A button of the side bar: a sign with its name below
Rectangle {
    id: tool
    property string sign
    property string name
    property bool on: false
    signal clicked()
    width: 104; height: 92
    color: on ? "black" : "white"
    radius: 10
    Sign { anchors { horizontalCenter: parent.horizontalCenter; top: parent.top; topMargin: 10 } width: 46; height: 46; name: tool.sign; color: tool.on ? "white" : "black" }
    Text { anchors { horizontalCenter: parent.horizontalCenter; bottom: parent.bottom; bottomMargin: 7 } text: tool.name; font.pixelSize: 20; color: tool.on ? "white" : "black" }
    MouseArea { anchors.fill: parent; onClicked: tool.clicked() }
}
