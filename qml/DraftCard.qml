import QtQuick
import Reviewnicorn.Core

// A comment the reviewer has written but not yet submitted.
Rectangle {
    id: root
    property var store
    property var draft

    implicitHeight: content.height + 20
    color: Theme.card
    radius: 8
    border.width: 1
    border.color: Theme.fade(Theme.yellow, 0.7)

    Column {
        id: content
        x: 10
        y: 10
        width: parent.width - 20
        spacing: 6
        Item {
            width: parent.width
            height: 20
            Row {
                anchors.verticalCenter: parent.verticalCenter
                spacing: 6
                Badge { text: "Pending"; tint: Theme.yellow }
                Text {
                    visible: !!root.draft.isRange
                    anchors.verticalCenter: parent.verticalCenter
                    text: root.draft.lineLabel
                    textFormat: Text.PlainText
                    color: Theme.secondary
                    font.pixelSize: 11
                }
            }
            IconButton {
                anchors { right: parent.right; verticalCenter: parent.verticalCenter }
                text: "Delete"
                color: Theme.red
                onClicked: root.store.removeDraft(root.draft.id)
            }
        }
        TextEdit {
            width: parent.width
            readOnly: true
            selectByMouse: true
            textFormat: TextEdit.MarkdownText
            wrapMode: TextEdit.Wrap
            text: root.draft.body
            color: Theme.text
            selectionColor: Theme.textSelection
            selectedTextColor: Theme.text
            font.pixelSize: 13
        }
    }
}
