import QtQuick
import Kit

// The window every app of ours starts from. It sleeps as the reader does: on the power button, when the cover closes
// and after the reader's "sleep after" time without use, showing the reader's sleep picture.
Window {
    id: window
    signal sleeping()                  // save now: the battery may run out before the tablet wakes
    signal woke()
    default property alias content: body.data
    width: Screen.width > 0 ? Screen.width : 1620
    height: Screen.height > 0 ? Screen.height : 2160
    visible: true
    color: "white"

    Item { id: body; anchors.fill: parent }

    Power {
        id: power
        onSleepWanted: { window.sleeping(); sleepScreen.visible = true; settle.restart(); }
        onWoke: { sleepScreen.visible = false; window.woke(); }
    }
    // Sleep once the picture is drawn; the panel itself is waited for in sleepNow
    Timer { id: settle; interval: 300; onTriggered: power.sleepNow() }

    Rectangle {
        id: sleepScreen
        visible: false
        anchors.fill: parent
        z: 1e6
        color: "white"
        MouseArea { anchors.fill: parent }
        RefreshMode { anchors.fill: parent; mode: "UI" }      // the clean refresh: this picture stays for hours
        Image { anchors.fill: parent; source: power.picture; fillMode: Image.PreserveAspectFit }
    }
}
