import QtQuick
import Reviewnicorn.Core

// One of the AI's points of interest, drawn as a paper note that can be dragged around.
Item {
    id: root
    property var store
    property string noteId
    property string label
    property string text
    // The diff the note belongs to: its left edge and width in the list, and whether it is in two columns.
    property real diffX: 0
    property real diffWidth: 0
    property bool split: false
    // The line the note is about, and how far down a pile of notes on the same line this one is.
    property real lineY: 0
    property int stack: 0

    // Where the note rests is kept as a distance from an edge of a column of the diff: the left or right
    // edge, whichever was nearer, of the column most of the note was over when it was let go. So when
    // the window is resized the note stays with the code it was put beside. A note never moved hangs off
    // the right edge.
    readonly property int columns: split ? 2 : 1
    readonly property real columnWidth: diffWidth / columns
    property var anchor: {
        const stored = store.noteAnchor(noteId)
        return stored.side ? stored : { column: 1, side: "right", dx: -(width + 28 + stack * 18), dy: 6 + stack * 18 }
    }
    readonly property real restX: {
        const column = Math.min(anchor.column, columns - 1)
        return diffX + (anchor.side === "left" ? column : column + 1) * columnWidth + anchor.dx
    }
    readonly property real restY: lineY + anchor.dy

    // While it is held, it goes where the pointer takes it.
    property bool dragging: false
    property real dragX: 0
    property real dragY: 0

    width: 200
    height: content.height + 18
    // Whole pixels: text at a fractional position is blurry.
    x: Math.round(dragging ? dragX : restX)
    y: Math.round(dragging ? dragY : restY)
    z: dragging ? 2 : 1
    scale: dragging ? 1.04 : 1
    Behavior on scale { NumberAnimation { duration: 150; easing.type: Easing.OutQuad } }

    function settle() {
        const centre = dragX + width / 2 - diffX
        const column = Math.max(0, Math.min(columns - 1, Math.floor(centre / columnWidth)))
        const left = column * columnWidth, right = left + columnWidth
        const side = centre - left < right - centre ? "left" : "right"
        anchor = { column: column, side: side, dx: dragX - diffX - (side === "left" ? left : right), dy: dragY - lineY }
        store.setNoteAnchor(noteId, anchor)
    }

    // The paper and its shadow.
    Rectangle {
        anchors.fill: parent
        anchors.topMargin: root.dragging ? 10 : 2
        anchors.leftMargin: 1
        anchors.rightMargin: -1
        anchors.bottomMargin: root.dragging ? -10 : -2
        color: "#000000"
        opacity: root.dragging ? 0.2 : 0.16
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
    // A plain mouse area, not a drag handler: the note is picked up the moment the button goes down and
    // follows every movement from then on, with no distance to cover first.
    MouseArea {
        anchors.fill: parent
        cursorShape: root.dragging ? Qt.ClosedHandCursor : Qt.OpenHandCursor
        // Where on the note the pointer took hold, measured in the list so the note's own lift doesn't shift it.
        property point hold
        onPressed: (mouse) => {
            const at = mapToItem(root.parent, mouse.x, mouse.y)
            hold = Qt.point(at.x - root.x, at.y - root.y)
            root.dragX = root.x
            root.dragY = root.y
            root.dragging = true
        }
        onPositionChanged: (mouse) => {
            if (!root.dragging) return
            const at = mapToItem(root.parent, mouse.x, mouse.y)
            root.dragX = at.x - hold.x
            root.dragY = at.y - hold.y
        }
        onReleased: {
            if (!root.dragging) return
            root.settle()
            root.dragging = false
        }
        onCanceled: root.dragging = false
    }
    Tip { text: "Drag to move this note"; hold: root.dragging }
}
