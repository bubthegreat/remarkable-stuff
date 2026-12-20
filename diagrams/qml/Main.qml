import QtQuick
import Diagrams

Window {
    id: window
    width: Screen.width > 0 ? Screen.width : 1620
    height: Screen.height > 0 ? Screen.height : 2160
    visible: true
    title: "Diagrams"
    color: "white"

    property string startWith
    Component.onCompleted: if (startWith !== "") openFile(startWith)

    function openFile(path) {
        if (canvas.open(path)) filesPage.visible = false;
    }

    Preferences { id: preferences }

    Canvas {
        id: canvas
        objectName: "canvas"
        anchors { top: bar.bottom; bottom: parent.bottom }
        x: preferences.barOnTheRight ? 0 : sideBar.width + 2
        width: parent.width - sideBar.width - 2
        onNotice: (text) => { noticeText.text = text; noticeTimer.restart(); }
    }

    SideBar {
        id: sideBar
        canvas: canvas
        shapesOpen: shapesPanel.visible
        anchors { top: bar.bottom; bottom: parent.bottom }
        x: preferences.barOnTheRight ? parent.width - width : 0
        onMoreShapes: { if (canvas.tool === "place") canvas.tool = "write"; else shapesPanel.visible = !shapesPanel.visible; }
        onChosen: (style, w, h, label) => { shapesPanel.visible = false; canvas.place(style, w, h, label); }
        onFlip: preferences.barOnTheRight = !preferences.barOnTheRight
        onMenuWanted: (which, y, style, pinned) => {
            const plain = "edgeStyle=orthogonalEdgeStyle;rounded=1;orthogonalLoop=1;jettySize=auto;html=1;";
            menu.which = which; menu.style = style;
            if (which === "select")
                menu.show([{text: "Box: what is all inside", value: "box"}, {text: "Lasso: draw around it", value: "lasso"}], canvas.selectMode, y + bar.height);
            else if (which === "connect")
                menu.show([{text: "Arrow", value: plain + "endArrow=block;endFill=1;"},
                           {text: "Straight arrow", value: "html=1;endArrow=block;endFill=1;"},
                           {text: "Curved arrow", value: "edgeStyle=orthogonalEdgeStyle;curved=1;html=1;endArrow=block;endFill=1;"},
                           {text: "Arrow at both ends", value: plain + "startArrow=block;startFill=1;endArrow=block;endFill=1;"},
                           {text: "Dashed arrow", value: plain + "dashed=1;endArrow=block;endFill=1;"},
                           {text: "Line, no arrow", value: plain + "endArrow=none;"}], canvas.connector, y + bar.height);
            else menu.show([{text: pinned ? "Unpin" : "Pin to the bar", value: "pin"}, {text: "Remove from the bar", value: "remove"}], "", y + bar.height);
        }
    }
    Rectangle { anchors { top: bar.bottom; bottom: parent.bottom } x: preferences.barOnTheRight ? sideBar.x - 2 : sideBar.width; width: 2; color: "black" }

    Rectangle {
        id: bar
        width: parent.width
        height: 86
        color: "white"
        Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 2; color: "black" }
        MouseArea { anchors.fill: parent }
        RefreshMode { anchors.fill: parent; mode: "Animation" }

        Row {
            id: left
            anchors { left: parent.left; leftMargin: 8; verticalCenter: parent.verticalCenter }
            spacing: 4
            Button { height: 74; visible: !canvas.closeUp; text: "Files"; onClicked: { canvas.close(); filesPage.show(); } }
            Button { height: 74; visible: canvas.closeUp; text: "Done"; on: true; onClicked: canvas.leaveCloseUp() }
            Button { height: 74; sign: "undo"; enabled_: canvas.canUndo; onClicked: canvas.undo() }
            Button { height: 74; sign: "redo"; enabled_: canvas.canRedo; onClicked: canvas.redo() }
        }
        Text {
            anchors { left: left.right; leftMargin: 16; right: right.left; rightMargin: 16; verticalCenter: parent.verticalCenter }
            horizontalAlignment: Text.AlignHCenter
            elide: Text.ElideRight
            text: canvas.closeUp ? "Everything you write now belongs to this shape" : canvas.title
            font.pixelSize: 28
        }
        Row {
            id: right
            anchors { right: parent.right; rightMargin: 8; verticalCenter: parent.verticalCenter }
            visible: !canvas.closeUp
            spacing: 4
            Button { height: 74; visible: canvas.pages > 1; text: "‹"; size: 44; enabled_: canvas.page > 0; onClicked: canvas.showPage(canvas.page - 1) }
            Button {                                 // all pages, a new one, a new name
                height: 74; text: canvas.pages > 1 ? (canvas.page + 1) + "/" + canvas.pages : "Pages"
                onClicked: {
                    const p = mapToItem(null, width / 2, height);
                    menu.which = "page";
                    menu.showAt(canvas.pageNames().map((n, i) => ({text: n, value: String(i)})).concat([{text: "New page", value: "new"}, {text: "Rename this page", value: "rename"}]),
                                String(canvas.page), p.x, p.y + 10, false);
                }
            }
            Button { height: 74; visible: canvas.pages > 1; text: "›"; size: 44; enabled_: canvas.page < canvas.pages - 1; onClicked: canvas.showPage(canvas.page + 1) }
            Button { height: 74; text: "−"; size: 44; onClicked: canvas.zoomBy(1 / 1.4) }
            Button { height: 74; text: canvas.zoomPercent + "%"; implicitWidth: 110; onClicked: canvas.zoomBy(100 / canvas.zoomPercent) }
            Button { height: 74; text: "+"; size: 44; onClicked: canvas.zoomBy(1.4) }
            Button { height: 74; sign: "grid"; on: canvas.grid; onClicked: canvas.grid = !canvas.grid }
            Button { height: 74; sign: "fit"; onClicked: canvas.fit() }
        }
    }

    Rectangle {                                      // what to do next, for tools that wait for something
        anchors { top: bar.bottom; topMargin: 16; horizontalCenter: canvas.horizontalCenter }
        visible: hint.text !== "" && !shapesPanel.visible
        width: hint.implicitWidth + 40; height: 60
        color: "white"; border.width: 2; radius: 10
        Text {
            id: hint
            anchors.centerIn: parent
            font.pixelSize: 28
            text: canvas.tool === "place" ? "Tap where the shape goes, or drag to draw it at a size"
                : canvas.tool === "connect" ? "Drag from one shape to another, or tap both"
                : canvas.tool === "select" ? (canvas.selectMode === "lasso" ? "Tap shapes to collect them, or draw around them with the marker" : "Tap shapes to collect them, or draw a box around them with the marker")
                : canvas.tool === "sketch" ? "Draw a box, circle, triangle or diamond, a line between two shapes, or an arrow"
                : canvas.tool === "erase" ? "Rub writing away. Cross a line, or a shape from outside, to delete it" : ""
        }
    }

    Menu {
        id: menu
        property string which
        property string style
        onTheRight: preferences.barOnTheRight
        barWidth: sideBar.width
        z: 10
        onPicked: (value) => {
            if (which === "select") canvas.selectMode = value;
            else if (which === "connect") canvas.connector = value;
            else if (which === "text") canvas.style({fontSize: value});
            else if (which === "line") canvas.style({strokeWidth: value});
            else if (which === "arrange") {
                if (value === "front" || value === "back") canvas.raiseSelected(value === "front");
                else if (value === "forward" || value === "backward") canvas.stepSelected(value === "forward");
                else if (value === "group") canvas.groupSelected();
                else if (value === "ungroup") canvas.ungroupSelected();
                else canvas.setLocked(true);
            } else if (which === "page") {
                if (value === "new") canvas.addPage();
                else if (value === "rename") labelEntry.ask("Page name", canvas.pageNames()[canvas.page], false, (text) => canvas.renamePage(canvas.page, text));
                else canvas.showPage(parseInt(value));
            } else if (which === "new") filesPage.create(value);
            else if (value === "pin") sideBar.pin(style);
            else sideBar.remove(style);
        }
    }

    SelectionBar {
        canvas: canvas
        visible: canvas.selected !== "" && !shapesPanel.visible && !labelEntry.visible
        anchors { bottom: parent.bottom; bottomMargin: 24; horizontalCenter: canvas.horizontalCenter }
        onTypeLabel: labelEntry.ask("Label", canvas.label(), true, (text) => canvas.setLabel(text))
        onMenuWanted: (which, items, current, x, y) => { menu.which = which; menu.showAt(items, current, x, y, true); }
    }

    ShapesPanel {
        id: shapesPanel
        visible: false
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
        onChosen: (style, w, h, label) => { visible = false; canvas.place(style, w, h, label); }
        onClosed: visible = false
    }

    FilesPage {
        id: filesPage
        anchors.fill: parent
        onOpened: (path) => window.openFile(path)
        onRenameWanted: (path, name) => labelEntry.ask("Name", name, false, (text) => filesPage.rename(path, text))
        onNewWanted: (x, y) => {
            menu.which = "new";
            menu.showAt([{text: "Blank", value: ""}, {text: "Flowchart", value: "flowchart"}, {text: "Org chart", value: "org-chart"}, {text: "Mind map", value: "mind-map"},
                         {text: "Swimlanes", value: "swimlanes"}, {text: "Timeline", value: "timeline"}, {text: "Kanban board", value: "kanban"}], "-", x, y, false);
        }
    }

    TextEntry { id: labelEntry; visible: false; anchors { left: parent.left; right: parent.right; bottom: parent.bottom } }

    Rectangle {
        anchors { bottom: parent.bottom; bottomMargin: 150; horizontalCenter: parent.horizontalCenter }
        visible: noticeTimer.running
        width: Math.min(parent.width - 80, noticeText.implicitWidth + 60); height: noticeText.height + 40
        color: "black"; radius: 10
        Text { id: noticeText; anchors.centerIn: parent; width: Math.min(implicitWidth, window.width - 140); wrapMode: Text.Wrap; color: "white"; font.pixelSize: 30 }
        Timer { id: noticeTimer; interval: 5000 }
    }
}
