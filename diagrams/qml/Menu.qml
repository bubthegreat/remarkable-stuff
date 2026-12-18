import QtQuick
import Diagrams

// A short list to choose from, beside the side bar. Any tap outside closes it.
Item {
    id: menu
    property var items: []                           // [{text, value}]
    property string current                          // the value that is chosen now
    property real at: 0                              // the height of what opened it
    property bool onTheRight: false                  // the side bar is on the right
    property real barWidth: 0
    signal picked(string value)
    anchors.fill: parent
    visible: false
    function show(list, chosen, y) { items = list; current = chosen; at = y; visible = true; }
    MouseArea { anchors.fill: parent; onPressed: (mouse) => { menu.visible = false; mouse.accepted = false; } }   // and the tap goes on
    Rectangle {
        x: menu.onTheRight ? menu.width - menu.barWidth - width - 10 : menu.barWidth + 10
        y: Math.max(10, Math.min(menu.at, menu.height - height - 10))
        width: 380; height: column.height + 16
        color: "white"; border.width: 2; radius: 12
        MouseArea { anchors.fill: parent }
        Column {
            id: column
            x: 8; y: 8; spacing: 4
            Repeater {
                model: menu.items
                Button {
                    required property var modelData
                    width: 364
                    text: modelData.text
                    on: modelData.value === menu.current
                    onClicked: { menu.visible = false; menu.picked(modelData.value); }
                }
            }
        }
    }
}
