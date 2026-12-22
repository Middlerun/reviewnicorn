import QtQuick
import QtQuick.Controls
import Reviewnicorn.Core

// The pop-up that finishes a review: a summary, a verdict, and the pending comments go with it.
Popup {
    id: root
    property var store
    property string event: "COMMENT"
    property bool submitting: false
    readonly property bool isOwnPR: !!store.details.author && store.details.author.login === store.details.viewerLogin
    readonly property bool canSubmit: {
        const hasBody = editor.text.trim().length > 0
        return event === "APPROVE" || (event === "COMMENT" ? hasBody || store.drafts.length > 0 : hasBody)
    }

    width: 452
    padding: 16
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent
    background: Rectangle { color: Theme.window; border.color: Theme.border; radius: 10 }

    contentItem: Item {
        implicitWidth: content.implicitWidth
        implicitHeight: content.implicitHeight
        // A click anywhere in the dialog belongs to it, not to whatever is behind it.
        MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons }
        Column {
            id: content
            width: parent.width
            spacing: 12
            Text { text: "Finish your review"; color: Theme.text; font.pixelSize: 14; font.weight: Font.DemiBold }
            MarkdownEditor {
                id: editor
                width: parent.width
                store: root.store
                editorHeight: 120
                autoFocus: true
            }
            Column {
                spacing: 6
                Repeater {
                    model: [["COMMENT", "Comment"], ["APPROVE", "Approve"], ["REQUEST_CHANGES", "Request changes"]]
                    Row {
                        id: choice
                        required property var modelData
                        spacing: 6
                        Rectangle {
                            anchors.verticalCenter: parent.verticalCenter
                            width: 14
                            height: 14
                            radius: 7
                            color: root.event === choice.modelData[0] ? Theme.accent : "transparent"
                            border.width: 1
                            border.color: root.event === choice.modelData[0] ? Theme.accent : Theme.tertiary
                            Rectangle { anchors.centerIn: parent; width: 5; height: 5; radius: 3; color: "#ffffff"; visible: root.event === choice.modelData[0] }
                        }
                        Text { text: choice.modelData[1]; color: Theme.text; font.pixelSize: 13 }
                        TapHandler {
                            gesturePolicy: TapHandler.ReleaseWithinBounds
                            onTapped: root.event = choice.modelData[0]
                        }
                    }
                }
            }
            Text {
                visible: root.isOwnPR
                width: parent.width
                text: "This is your own pull request, so GitHub will only accept a comment."
                color: Theme.secondary
                font.pixelSize: 11
                wrapMode: Text.Wrap
            }
            Item {
                width: parent.width
                height: 26
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    text: root.store.drafts.length === 0 ? "No pending comments" : root.store.drafts.length + " pending comments"
                    color: Theme.secondary
                    font.pixelSize: 11
                }
                Row {
                    anchors.right: parent.right
                    spacing: 8
                    Btn { text: "Cancel"; onClicked: root.close() }
                    Btn {
                        text: "Submit review"
                        primary: true
                        busy: root.submitting
                        enabled: root.canSubmit
                        onClicked: {
                            root.submitting = true
                            root.store.submitReview(root.event, editor.text, (ok) => {
                                root.submitting = false
                                if (ok) {
                                    editor.text = ""
                                    root.close()
                                    App.refreshInbox()
                                }
                            })
                        }
                    }
                }
            }
        }
    }
}
