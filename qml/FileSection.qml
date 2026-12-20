import QtQuick
import Reviewnicorn.Core

// One file in the list: its header, its diff when expanded, and the gap below it.
Item {
    id: root
    property var store
    property var item
    // Where this row starts in the scrolling content, and what part of that content is on screen.
    property real contentTop: 0
    property real scrollY: 0
    property real viewHeight: 0
    // Where sticky notes are drawn: above the whole list, so they can be dragged anywhere in it.
    property Item noteLayer
    readonly property real indent: item.depth * 28
    readonly property real fileSpacing: 12
    readonly property Item body: bodyLoader.item

    implicitHeight: header.height + (item.expanded ? bodyFrame.height : 0) + fileSpacing

    // The position of a line of this file's diff in the scrolling content, or -1 if it isn't drawn.
    function lineTop(lineID) {
        if (!body) return -1
        const y = body.lineY(lineID)
        return y < 0 ? -1 : contentTop + bodyFrame.y + y
    }

    TreeGuides { anchors.fill: parent; depth: root.item.depth; continuing: root.item.continuing; gapBelow: root.fileSpacing }

    FileHeader {
        id: header
        x: root.indent
        width: parent.width - root.indent
        store: root.store
        item: root.item
    }
    Rectangle {
        id: bodyFrame
        visible: root.item.expanded
        x: root.indent
        y: header.height - 1
        width: parent.width - root.indent
        height: (bodyLoader.item ? bodyLoader.item.implicitHeight : 46) + 2
        color: Theme.card
        border.width: 1
        border.color: Theme.border

        Loader {
            id: bodyLoader
            x: 1
            y: 1
            width: parent.width - 2
            active: root.item.expanded
            sourceComponent: DiffBody {
                store: root.store
                path: root.item.path
                viewTop: root.scrollY - root.contentTop - bodyFrame.y - 1
                viewHeight: root.viewHeight
            }
        }
    }

    // The AI's notes, pinned beside the lines they are about.
    // Not a Repeater: the notes live in another item, and a Repeater keeps its children beside itself.
    Instantiator {
        model: bodyLoader.item && bodyLoader.item.hasDiff ? bodyLoader.item.diff.notes : null
        delegate: StickyNote {
            required property var item
            parent: root.noteLayer
            store: root.store
            noteId: item.id
            label: item.label
            text: item.text
            diffX: root.x + bodyFrame.x
            diffWidth: bodyFrame.width
            split: Prefs.splitDiff
            lineY: root.contentTop + bodyFrame.y + item.y
            stack: item.stack
        }
    }
}
