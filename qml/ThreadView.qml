import QtQuick
import Reviewnicorn.Core

// An existing review thread, with reply and resolve controls. Any thread can be collapsed to one line;
// resolved threads start collapsed.
Rectangle {
    id: root
    property var store
    property var thread
    // When true the thread sits inside another card, so it draws no border of its own.
    property bool embedded: false
    // The reader's choice to collapse or expand; until they make one, a resolved thread is collapsed.
    property var choice: store.scratch("collapse:" + thread.id)
    readonly property bool collapsed: choice === undefined || choice === null ? thread.isResolved : choice
    readonly property var first: thread.comments.length > 0 ? thread.comments[0] : null
    property bool busy: false

    implicitHeight: content.height + 20
    color: embedded ? "transparent" : Theme.card
    radius: 8
    border.width: embedded ? 0 : 1
    border.color: Theme.border

    function setCollapsed(value) {
        choice = value
        store.setScratch("collapse:" + thread.id, value)
    }

    Column {
        id: content
        x: 10
        y: 10
        width: parent.width - 20
        spacing: 10

        Item {
            width: parent.width
            height: 18
            Rectangle {
                anchors { fill: parent; margins: -4 }
                radius: 5
                color: headHover.hovered ? Theme.hover : "transparent"
            }
            Row {
                anchors.verticalCenter: parent.verticalCenter
                spacing: 6
                Icon {
                    anchors.verticalCenter: parent.verticalCenter
                    name: root.collapsed ? "chevron-right" : "chevron-down"
                    size: 11
                    color: Theme.secondary
                }
                Avatar { visible: root.collapsed; anchors.verticalCenter: parent.verticalCenter; user: root.first ? root.first.author : null; size: 16 }
                Text {
                    visible: root.collapsed
                    text: root.first && root.first.author.login ? root.first.author.login : "ghost"
                    textFormat: Text.PlainText
                    color: Theme.text
                    font.pixelSize: 11
                    font.weight: Font.Medium
                }
                Text {
                    text: root.thread.comments.length === 1 ? "1 comment" : root.thread.comments.length + " comments"
                    color: Theme.secondary
                    font.pixelSize: 11
                }
                Text {
                    visible: root.thread.startLine > 0 && root.thread.line > 0 && root.thread.startLine !== root.thread.line
                    text: "on lines " + root.thread.startLine + "–" + root.thread.line
                    color: Theme.secondary
                    font.pixelSize: 11
                }
                Row {
                    visible: root.thread.isResolved
                    spacing: 3
                    Icon { anchors.verticalCenter: parent.verticalCenter; name: "circle-check"; size: 11; color: Theme.green }
                    Text { text: "Resolved"; color: Theme.green; font.pixelSize: 11 }
                }
            }
            Text {
                anchors { right: parent.right; verticalCenter: parent.verticalCenter }
                text: root.collapsed ? "Show" : "Hide"
                color: Theme.secondary
                font.pixelSize: 11
            }
            HoverHandler { id: headHover; cursorShape: Qt.PointingHandCursor }
            TapHandler { onTapped: root.setCollapsed(!root.collapsed) }
            Tip { text: root.collapsed ? "Expand this thread" : "Collapse this thread" }
        }

        Repeater {
            model: root.collapsed ? [] : root.thread.comments
            Column {
                required property var modelData
                width: content.width
                spacing: 4
                CommentHeader { author: modelData.author; date: modelData.date }
                CommentBody { width: parent.width; store: root.store; html: modelData.bodyHTML; meta: modelData.meta }
            }
        }
        Row {
            visible: !root.collapsed
            width: parent.width
            spacing: 8
            Field {
                id: reply
                width: parent.width - replyButton.width - resolveButton.width - 16
                placeholderText: "Reply…"
                text: root.store.scratch("reply:" + root.thread.id) || ""
                onTextChanged: root.store.setScratch("reply:" + root.thread.id, text)
            }
            Btn {
                id: replyButton
                text: "Reply"
                busy: root.busy
                enabled: reply.text.trim().length > 0
                onClicked: {
                    root.busy = true
                    const id = root.thread.id
                    const store = root.store
                    store.setScratch("reply:" + id, "")
                    store.reply(id, reply.text, (ok) => { root.busy = false })
                }
            }
            Btn {
                id: resolveButton
                text: root.thread.isResolved ? "Unresolve" : "Resolve"
                enabled: !root.busy
                onClicked: root.store.setResolved(root.thread.id, !root.thread.isResolved)
            }
        }
    }
}
