import QtQuick
import Diagrams

Rectangle {
    id: page
    signal opened(string path)
    signal renameWanted(string path, string name)
    signal newWanted(real x, real y)                 // which kind of diagram: Main asks
    function create(from) { const path = files.create(from); if (path !== "") page.opened(path); }
    property string chosen                           // the file whose actions are shown
    color: "white"
    function show() { chosen = ""; files.refresh(); visible = true; }
    function rename(path, name) { files.rename(path, name); chosen = ""; }
    MouseArea { anchors.fill: parent }
    Files { id: files }

    Text { id: heading; x: 40; y: 34; text: "Diagrams"; font.pixelSize: 52 }
    Row {
        anchors { right: parent.right; rightMargin: 24; verticalCenter: heading.verticalCenter }
        spacing: 12
        Button { text: "New diagram"; on: true; onClicked: { const p = mapToItem(null, width / 2, height); page.newWanted(p.x, p.y + 10); } }
        Button { text: "Quit"; onClicked: Qt.quit() }
    }
    ListView {
        id: fileList
        anchors { top: heading.bottom; topMargin: 40; left: parent.left; right: parent.right; bottom: where.top; bottomMargin: 16; leftMargin: 40; rightMargin: 24 }
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        model: files.list
        delegate: Item {
            id: row
            required property var modelData
            readonly property bool open: page.chosen === modelData.path
            width: ListView.view.width - 44; height: 120
            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: "#999999" }
            MouseArea { anchors.fill: parent; onClicked: page.opened(row.modelData.path) }
            Text { anchors { left: parent.left; right: actions.left; rightMargin: 10 } y: 22; elide: Text.ElideRight; text: row.modelData.name; font.pixelSize: 36 }
            Text { y: 72; text: row.modelData.changed; font.pixelSize: 25; color: "#555555" }
            Row {
                id: actions
                anchors { right: parent.right; verticalCenter: parent.verticalCenter }
                spacing: 6
                Button { visible: row.open; text: "Rename"; onClicked: page.renameWanted(row.modelData.path, row.modelData.name) }
                // The file changes last: that makes the list, and these buttons, anew
                Button { visible: row.open; text: "Copy"; onClicked: { const path = row.modelData.path; page.chosen = ""; files.copy(path); } }
                Button { visible: row.open; text: "Trash"; onClicked: { const path = row.modelData.path; page.chosen = ""; files.trash(path); } }
                Button { text: row.open ? "×" : "…"; size: 40; onClicked: page.chosen = row.open ? "" : row.modelData.path }
            }
        }
        Text { anchors.centerIn: parent; visible: parent.count === 0; text: "No diagrams yet"; font.pixelSize: 34; color: "#555555" }
    }
    Scroller { list: fileList }
    Text { id: where; anchors { left: parent.left; leftMargin: 40; bottom: parent.bottom; bottomMargin: 24 } text: "draw.io files in " + files.folder; font.pixelSize: 24; color: "#555555" }
}
