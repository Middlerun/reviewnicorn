import QtQuick
import Reviewnicorn.Core

// The box a new line comment is written in.
Rectangle {
    id: root
    property var store
    property bool posting: false
    readonly property bool isEmpty: store.composerText.trim().length === 0

    implicitHeight: content.height + 20
    color: Theme.card
    radius: 8
    border.width: 1
    border.color: Theme.tertiary

    Keys.onEscapePressed: store.cancelComposing()

    Column {
        id: content
        x: 10
        y: 10
        width: parent.width - 20
        spacing: 8

        Text {
            width: parent.width
            text: root.store.composingLabel + (root.store.composingIsRange
                ? ". Shift-click a + to change the range." : ". Shift-click another line's + to comment on a range.")
            textFormat: Text.PlainText
            color: Theme.secondary
            font.pixelSize: 11
            wrapMode: Text.Wrap
        }
        MarkdownEditor {
            id: editor
            width: parent.width
            store: root.store
            editorHeight: 80
            autoFocus: true
            Component.onCompleted: text = root.store.composerText
            onTextChanged: if (root.store.composerText !== text) root.store.composerText = text
            onSubmitted: if (!root.isEmpty && !root.posting) root.store.addDraft()
        }
        Row {
            anchors.right: parent.right
            spacing: 8
            Btn { text: "Cancel"; onClicked: root.store.cancelComposing() }
            Btn {
                text: "Add single comment"
                tip: "Post this comment now, on its own"
                busy: root.posting
                enabled: !root.isEmpty
                onClicked: {
                    root.posting = true
                    const self = root
                    root.store.postComment((ok) => { if (self) self.posting = false })
                }
            }
            Btn {
                text: root.store.drafts.length === 0 ? "Start a review" : "Add review comment"
                tip: "Keep this comment pending until you submit your review (Ctrl+Return)"
                primary: true
                enabled: !root.isEmpty && !root.posting
                onClicked: root.store.addDraft()
            }
        }
    }
}
