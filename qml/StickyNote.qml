import QtQuick
import Reviewnicorn.Core

// One of the AI's points of interest, drawn as a paper note that can be dragged around.
Item {
    id: root
    property var store
    property string noteId
    property string label
    property string text
    // Where the note is pinned, before the reader moves it.
    property real homeX: 0
    property real homeY: 0
    // How far the reader has moved it from there. While it is being dragged this follows the pointer.
    property point settled: store.noteOffset(noteId)
    // Where `settled` stood when the current drag began.
    property point dragStart
    width: 200
    height: content.height + 18
    // Whole pixels: text at a fractional position is blurry.
    x: Math.round(homeX + settled.x)
    y: Math.round(homeY + settled.y)
    z: drag.active ? 2 : 1
    scale: drag.active ? 1.04 : 1
    Behavior on scale { NumberAnimation { duration: 150; easing.type: Easing.OutQuad } }

    // The paper and its shadow.
    Rectangle {
        anchors.fill: parent
        anchors.topMargin: drag.active ? 10 : 2
        anchors.leftMargin: 1
        anchors.rightMargin: -1
        anchors.bottomMargin: drag.active ? -10 : -2
        color: "#000000"
        opacity: drag.active ? 0.2 : 0.16
        radius: 2
    }
    Rectangle {
        anchors.fill: parent
        color: Theme.note
        border.width: 1
        border.color: Theme.noteEdge
        antialiasing: true
    }
    Column {
        id: content
        x: 11
        y: 8
        width: parent.width - 22
        spacing: 3
        Text { text: root.label; color: Theme.fade(Theme.noteText, 0.5); font.family: Theme.monoFamily; font.pixelSize: 10 }
        Text {
            width: parent.width
            text: root.text
            textFormat: Text.PlainText
            color: Theme.noteText
            font.pixelSize: 13
            wrapMode: Text.Wrap
        }
    }
    DragHandler {
        id: drag
        target: null
        cursorShape: Qt.SizeAllCursor
        // The distance moved is worked out here, from where the pointer went down to where it is now, and
        // not taken from the handler's own running translation: that one is kept after a drag ends and
        // cleared when the next begins, which sent a note that had been moved back to where it started.
        onActiveChanged: {
            if (active) root.dragStart = root.settled
            else root.store.setNoteOffset(root.noteId, root.settled)
        }
        onCentroidChanged: {
            if (!active) return
            root.settled = Qt.point(root.dragStart.x + centroid.scenePosition.x - centroid.scenePressPosition.x,
                                    root.dragStart.y + centroid.scenePosition.y - centroid.scenePressPosition.y)
        }
    }
    HoverHandler { cursorShape: Qt.OpenHandCursor }
    Tip { text: "Drag to move this note"; hold: drag.active }
}
