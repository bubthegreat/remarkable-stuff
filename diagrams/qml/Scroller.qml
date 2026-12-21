import QtQuick
import Diagrams
import Kit

// The scroll bar of a list: shows where you are, and can be dragged. Also makes the panel quick while the list moves.
Item {
    id: scroller
    required property Flickable list
    readonly property real share: list.contentHeight > 0 ? list.height / list.contentHeight : 1
    readonly property bool moving: list.moving || grip.pressed
    anchors { top: list.top; bottom: list.bottom; right: list.right }
    width: 44                                        // easy to grab; the visible bar is slimmer
    visible: share < 0.999
    z: 1
    onMovingChanged: if (moving) quick.mode = "Animation"; else calm.restart()
    Timer { id: calm; interval: 1000; onTriggered: if (!scroller.moving) quick.mode = "UI" }
    RefreshMode { id: quick; parent: scroller.list.parent; x: scroller.list.x; y: scroller.list.y; width: scroller.list.width; height: scroller.list.height }

    Rectangle { anchors { top: parent.top; bottom: parent.bottom; right: parent.right; rightMargin: 9 } width: 2; color: "#999999" }
    Rectangle {
        id: bar
        anchors { right: parent.right; rightMargin: 3 }
        width: 14; radius: 7; color: "black"
        height: Math.max(70, scroller.height * scroller.share)
        y: (scroller.height - height) * Math.max(0, Math.min(1, (scroller.list.contentY - scroller.list.originY) / Math.max(1, scroller.list.contentHeight - scroller.list.height)))
    }
    MouseArea {
        id: grip
        property real from: 0
        anchors.fill: parent
        preventStealing: true
        function go(y) {
            const room = scroller.height - bar.height;
            const at = Math.max(0, Math.min(1, (y - from) / Math.max(1, room)));
            scroller.list.contentY = scroller.list.originY + at * (scroller.list.contentHeight - scroller.list.height);
        }
        onPressed: (mouse) => { from = mouse.y >= bar.y && mouse.y <= bar.y + bar.height ? mouse.y - bar.y : bar.height / 2; go(mouse.y); }
        onPositionChanged: (mouse) => go(mouse.y)
    }
}
