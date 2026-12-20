import QtQuick
import Reviewnicorn.Core

// Writes a comment on the PR's conversation, and closes or reopens the PR.
Card {
    id: root
    property var store
    readonly property var details: store.details
    property bool busy: false
    readonly property bool isEmpty: editor.text.trim().length === 0
    readonly property bool canClose: details.state === "OPEN" && !!store.mergeInfo.canClose
    readonly property bool canReopen: details.state === "CLOSED" && !!store.mergeInfo.canReopen

    implicitHeight: content.height + 28
    enabled: !busy

    // `setOpen` of 1 reopens the PR after commenting, 0 closes it, -1 does neither.
    function post(setOpen) {
        busy = true
        store.comment(editor.text, setOpen, (ok) => {
            root.busy = false
            if (!ok) return
            editor.text = ""
            if (setOpen >= 0) App.refreshInbox()
        })
    }

    Column {
        id: content
        x: 14
        y: 14
        width: parent.width - 28
        spacing: 8
        Text { text: "Add a comment"; color: Theme.text; font.pixelSize: 12; font.weight: Font.DemiBold }
        MarkdownEditor {
            id: editor
            width: parent.width
            store: root.store
            editorHeight: 100
            onSubmitted: if (!root.isEmpty) root.post(-1)
        }
        Row {
            anchors.right: parent.right
            spacing: 10
            Btn {
                visible: root.canClose || root.canReopen
                text: root.canClose ? (root.isEmpty ? "Close pull request" : "Close with comment")
                                    : (root.isEmpty ? "Reopen pull request" : "Reopen with comment")
                onClicked: root.post(root.canClose ? 0 : 1)
            }
            Btn {
                text: "Comment"
                primary: true
                busy: root.busy
                enabled: !root.isEmpty
                tip: "Ctrl+Return"
                onClicked: root.post(-1)
            }
        }
    }
}
