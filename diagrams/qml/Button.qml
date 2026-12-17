import QtQuick
import Diagrams

Rectangle {
    id: button
    property string text
    property string sign                             // instead of a text
    property bool on: false
    property bool enabled_: true
    property int size: 30
    signal clicked()
    implicitWidth: Math.max(84, label.implicitWidth + 36)
    implicitHeight: 84
    color: on ? "black" : "white"
    radius: 10
    Text {
        id: label
        anchors.centerIn: parent
        text: button.text
        font.pixelSize: button.size
        color: button.on ? "white" : button.enabled_ ? "black" : "#aaaaaa"
    }
    Sign { anchors.centerIn: parent; visible: button.sign !== ""; width: 46; height: 46; name: button.sign; color: button.on ? "white" : button.enabled_ ? "black" : "#aaaaaa" }
    MouseArea { anchors.fill: parent; onClicked: if (button.enabled_) button.clicked() }
}
