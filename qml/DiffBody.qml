import QtQuick
import Reviewnicorn.Core

// A file's diff: the code, drawn by DiffView, with the controls that sit on it: the rows that reveal
// hidden lines, the comment threads under lines, and the + that starts a comment.
Item {
    id: root
    property var store
    property string path
    property bool whole: false
    // The part of this item that is on screen, in its own coordinates. Only that much of the code is drawn.
    property real viewTop: 0
    property real viewHeight: 0
    readonly property alias diff: diff
    readonly property int revealStep: 20
    readonly property bool hasDiff: diff.notice.length === 0 && !diff.large

    implicitHeight: hasDiff ? diff.implicitHeight : 46

    function lineY(lineID) { return diff.lineY(lineID) }

    component Expander: IconButton {
        anchors.verticalCenter: parent.verticalCenter
        color: Theme.accent
        iconSize: 11
        fontSize: 11
        padding: 3
    }

    Text {
        visible: diff.notice.length > 0
        anchors.centerIn: parent
        text: diff.notice
        textFormat: Text.PlainText
        color: Theme.secondary
        font.pixelSize: 12
    }
    Row {
        visible: diff.large
        anchors.centerIn: parent
        spacing: 10
        Text {
            anchors.verticalCenter: parent.verticalCenter
            text: "Large diff: " + diff.lineCount + " lines."
            color: Theme.secondary
            font.pixelSize: 12
        }
        Btn { text: "Load diff"; onClicked: root.store.showLargeDiff(root.path) }
    }

    DiffView {
        id: diff
        visible: root.hasDiff
        width: parent.width
        height: implicitHeight
        store: root.store
        path: root.path
        split: Prefs.splitDiff
        whole: root.whole
        viewTop: root.viewTop
        viewHeight: root.viewHeight

        // The line above a hunk: where it is in the file, controls to show the lines hidden above it, and
        // (on hover) a way to ask Claude about it. Under the last hunk, a row for the rest of the file.
        Repeater {
            model: diff.headers
            Rectangle {
                id: header
                required property var item
                readonly property bool isTail: item.kind === "tail"
                readonly property int count: isTail ? item.count : item.gapCount
                y: item.y
                width: diff.width
                height: 24
                color: Theme.hunk

                Row {
                    x: 4
                    height: parent.height
                    spacing: 4

                    // Above a hunk
                    Expander {
                        visible: !header.isTail && header.count > 0 && header.count <= root.revealStep
                        icon: "arrow-up-down"
                        text: header.count === 1 ? "1 hidden line" : header.count + " hidden lines"
                        tip: "Show the lines hidden here"
                        onClicked: root.store.reveal(root.path, header.item.gapFrom, header.item.gapTo)
                    }
                    // Lines just under the previous hunk; at the top of the file there is no previous hunk.
                    Expander {
                        visible: !header.isTail && header.count > root.revealStep && header.item.gapFrom > 1
                        icon: "arrow-down"
                        text: root.revealStep
                        tip: "Show " + root.revealStep + " more lines below the code above"
                        onClicked: root.store.reveal(root.path, header.item.gapFrom, header.item.gapFrom + root.revealStep - 1)
                    }
                    Expander {
                        visible: !header.isTail && header.count > root.revealStep
                        icon: "arrow-up"
                        text: root.revealStep
                        tip: "Show " + root.revealStep + " more lines above the code below"
                        onClicked: root.store.reveal(root.path, header.item.gapTo - root.revealStep + 1, header.item.gapTo)
                    }
                    Expander {
                        visible: !header.isTail && header.count > root.revealStep
                        icon: "arrow-up-down"
                        text: "All " + header.count
                        tip: "Show all " + header.count + " lines hidden here"
                        onClicked: root.store.reveal(root.path, header.item.gapFrom, header.item.gapTo)
                    }
                    Text {
                        visible: !header.isTail
                        anchors.verticalCenter: parent.verticalCenter
                        leftPadding: 4
                        text: header.isTail ? "" : header.item.header
                        textFormat: Text.PlainText
                        color: Theme.secondary
                        font.family: Theme.monoFamily
                        font.pixelSize: 11
                    }

                    // Under the last hunk. A count of -1 means the file's length isn't known yet.
                    Expander {
                        visible: header.isTail && header.count > 0 && header.count <= root.revealStep
                        icon: "arrow-down"
                        text: header.count === 1 ? "1 hidden line" : header.count + " hidden lines"
                        tip: "Show the rest of the file"
                        onClicked: root.store.reveal(root.path, header.item.from, -1)
                    }
                    Expander {
                        visible: header.isTail && (header.count < 0 || header.count > root.revealStep)
                        icon: "arrow-down"
                        text: root.revealStep
                        tip: "Show " + root.revealStep + " more lines"
                        onClicked: root.store.reveal(root.path, header.item.from, header.item.from + root.revealStep - 1)
                    }
                    Expander {
                        visible: header.isTail && (header.count < 0 || header.count > root.revealStep)
                        icon: "arrow-down-to-line"
                        text: header.count > 0 ? "All " + header.count : "Rest of file"
                        tip: "Show everything down to the end of the file"
                        onClicked: root.store.reveal(root.path, header.item.from, -1)
                    }
                }
                Expander {
                    visible: !header.isTail && !root.whole && rowHover.hovered
                    anchors.right: parent.right
                    anchors.rightMargin: 6
                    icon: "sparkles"
                    text: "Ask Claude"
                    tip: "Ask Claude about this part of the change"
                    onClicked: root.store.ask(root.path, header.item.lineID)
                }
                HoverHandler { id: rowHover }
            }
        }

        // Threads, pending comments and the composer, under the lines they belong to.
        Repeater {
            model: diff.attachments
            LineAttachments {
                id: attachment
                required property var item
                x: item.x
                y: item.y
                width: item.width
                height: contentHeight
                inset: item.inset
                store: root.store
                key: item.key
                onContentHeightChanged: diff.setAttachmentHeight(item.key, contentHeight)
                Component.onCompleted: diff.setAttachmentHeight(item.key, contentHeight)
                // Clicks and the pointer belong to the comments here, not to the code under them.
                MouseArea { anchors.fill: parent; z: -1; hoverEnabled: true; acceptedButtons: Qt.AllButtons }
            }
        }

        // The + beside the line under the pointer. DiffView takes the click.
        Icon {
            visible: diff.hoverKey.length > 0
            x: diff.hoverPosition.x + 3
            y: diff.hoverPosition.y + 1
            name: "square-plus"
            size: 17
            color: Theme.accent
        }
    }
}
