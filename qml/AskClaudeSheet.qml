import QtQuick
import QtQuick.Controls
import Reviewnicorn.Core

// A conversation with Claude about one file or one hunk of the pull request.
Popup {
    id: root
    property var store
    readonly property var session: store.asking
    readonly property var starters: ["Explain this change", "What could this break?", "Where else is this used?"]

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(680, parent.width - 40)
    height: Math.min(600, parent.height - 40)
    modal: true
    padding: 0
    visible: !!session
    closePolicy: Popup.CloseOnEscape
    onClosed: if (store.asking) store.closeAsk()
    onOpened: question.forceActiveFocus()
    background: Rectangle { color: Theme.window; border.color: Theme.border; radius: 10 }
    Overlay.modal: Rectangle { color: Qt.rgba(0, 0, 0, 0.35) }

    function send() {
        if (!session || session.status.length > 0 || question.text.trim().length === 0) return
        session.send(question.text)
        question.text = ""
    }

    contentItem: Item {
        Item {
            id: bar
            width: parent.width
            height: 48
            Row {
                x: 14
                anchors.verticalCenter: parent.verticalCenter
                spacing: 8
                Icon { anchors.verticalCenter: parent.verticalCenter; name: "sparkles"; size: 15; color: Theme.text }
                Text { text: "Ask Claude"; color: Theme.text; font.pixelSize: 14; font.weight: Font.DemiBold }
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    width: Math.min(implicitWidth, bar.width - 230)
                    text: root.session ? root.session.title : ""
                    textFormat: Text.PlainText
                    color: Theme.secondary
                    font.family: Theme.monoFamily
                    font.pixelSize: 12
                    elide: Text.ElideMiddle
                }
            }
            Btn { anchors { right: parent.right; rightMargin: 14; verticalCenter: parent.verticalCenter } text: "Done"; onClicked: root.close() }
            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.border }
        }

        ScrollPane {
            id: scroller
            anchors { left: parent.left; right: parent.right; top: bar.bottom; bottom: entry.top }
            contentHeight: messages.height + 32
            // Keep the newest of the conversation in view.
            onContentHeightChanged: scrollTo(contentHeight)

            Column {
                id: messages
                x: 16
                y: 16
                width: scroller.width - 32 - 8
                spacing: 14

                Text {
                    visible: !!root.session && root.session.messages.length === 0
                    width: parent.width
                    text: "Ask about this part of the pull request. Claude can read the rest of the code at the PR's head commit to answer."
                    color: Theme.secondary
                    font.pixelSize: 13
                    wrapMode: Text.Wrap
                }
                Row {
                    visible: !!root.session && root.session.messages.length === 0
                    spacing: 6
                    Repeater {
                        model: root.starters
                        Btn { required property string modelData; text: modelData; onClicked: root.session.send(modelData) }
                    }
                }
                Repeater {
                    model: root.session ? root.session.messages : []
                    Item {
                        id: message
                        required property var modelData
                        width: messages.width
                        height: bubble.height
                        Rectangle {
                            id: bubble
                            anchors.right: message.modelData.isUser ? parent.right : undefined
                            width: message.modelData.isUser ? Math.min(words.implicitWidth + 24, parent.width * 0.85) : parent.width
                            height: message.modelData.isUser ? words.height + 16 : answer.height
                            radius: 10
                            color: message.modelData.isUser ? Theme.fade(Theme.accent, 0.15) : "transparent"
                            // A question, shown as typed.
                            TextEdit {
                                id: words
                                visible: message.modelData.isUser
                                x: 12
                                y: 8
                                width: parent.width - 24
                                readOnly: true
                                selectByMouse: true
                                textFormat: TextEdit.PlainText
                                wrapMode: TextEdit.Wrap
                                text: message.modelData.isUser ? message.modelData.text : ""
                                color: Theme.text
                                selectionColor: Theme.textSelection
                                selectedTextColor: Theme.text
                                font.pixelSize: 13
                            }
                            // An answer is Markdown, drawn the way comments are.
                            HtmlText {
                                id: answer
                                visible: !message.modelData.isUser
                                width: parent.width
                                html: message.modelData.isUser ? "" : Helpers.markdownHtml(message.modelData.text)
                            }
                        }
                    }
                }
                Row {
                    visible: !!root.session && root.session.status.length > 0
                    spacing: 8
                    Spinner { anchors.verticalCenter: parent.verticalCenter; size: 14 }
                    Text { anchors.verticalCenter: parent.verticalCenter; text: root.session ? root.session.status : ""; textFormat: Text.PlainText; color: Theme.secondary; font.pixelSize: 13 }
                    Btn { text: "Stop"; onClicked: root.session.stop() }
                }
                Row {
                    visible: !!root.session && root.session.error.length > 0
                    spacing: 6
                    Icon { name: "triangle-alert"; size: 14; color: Theme.red }
                    Text { width: messages.width - 24; text: root.session ? root.session.error : ""; textFormat: Text.PlainText; color: Theme.red; font.pixelSize: 13; wrapMode: Text.Wrap }
                }
            }
        }

        Item {
            id: entry
            anchors.bottom: parent.bottom
            width: parent.width
            height: Math.min(question.implicitHeight, 110) + 28
            Rectangle { width: parent.width; height: 1; color: Theme.border }
            Flickable {
                anchors { left: parent.left; leftMargin: 14; right: ask.left; rightMargin: 8; top: parent.top; topMargin: 14; bottom: parent.bottom; bottomMargin: 14 }
                clip: true
                TextArea.flickable: Field {
                    id: question
                    placeholderText: "Ask a question…"
                    // Return asks; Shift-Return starts a new line.
                    Keys.onPressed: (event) => {
                        if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter) && !(event.modifiers & Qt.ShiftModifier)) {
                            root.send()
                            event.accepted = true
                        }
                    }
                }
            }
            Btn {
                id: ask
                anchors { right: parent.right; rightMargin: 14; bottom: parent.bottom; bottomMargin: 14 }
                text: "Ask"
                primary: true
                enabled: !!root.session && root.session.status.length === 0 && question.text.trim().length > 0
                onClicked: root.send()
            }
        }
    }
}
