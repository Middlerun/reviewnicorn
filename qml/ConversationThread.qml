import QtQuick
import Reviewnicorn.Core

// An inline thread as shown in the conversation: where it is, the code it's about, then the thread.
Card {
    id: root
    property var store
    property var thread
    // The last few lines of the hunk, which end at the commented line.
    readonly property var snippet: (thread.diffHunk || "").split("\n").filter((line) => !line.startsWith("@@")).slice(-4)

    implicitHeight: content.height
    clip: true

    Column {
        id: content
        width: parent.width

        Item {
            width: parent.width
            height: 28
            Row {
                id: where
                x: 10
                width: parent.width - 20 - showButton.width - 4
                anchors.verticalCenter: parent.verticalCenter
                spacing: 6
                Text {
                    width: Math.min(implicitWidth, parent.width - 160)
                    text: root.thread.path
                    textFormat: Text.PlainText
                    color: linkHover.hovered ? Theme.accent : Theme.text
                    font.family: Theme.monoFamily
                    font.pixelSize: 12
                    font.underline: linkHover.hovered
                    elide: Text.ElideLeft
                }
                Text {
                    visible: root.thread.line > 0
                    anchors.verticalCenter: parent.verticalCenter
                    text: root.thread.startLine > 0 && root.thread.startLine !== root.thread.line
                        ? "lines " + root.thread.startLine + "–" + root.thread.line : "line " + root.thread.line
                    color: linkHover.hovered ? Theme.accent : Theme.secondary
                    font.pixelSize: 11
                }
                Rectangle {
                    visible: root.thread.isOutdated
                    anchors.verticalCenter: parent.verticalCenter
                    width: outdated.implicitWidth + 10
                    height: 15
                    radius: 8
                    color: "transparent"
                    border.color: Theme.fade(Theme.orange, 0.7)
                    Text { id: outdated; anchors.centerIn: parent; text: "Outdated"; color: Theme.orange; font.pixelSize: 10; font.weight: Font.DemiBold }
                }
                HoverHandler { id: linkHover; cursorShape: Qt.PointingHandCursor }
                TapHandler {
                    gesturePolicy: TapHandler.ReleaseWithinBounds
                    onTapped: root.store.openThread(root.thread.id)
                }
            }
            IconButton {
                id: showButton
                anchors { right: parent.right; rightMargin: 2; verticalCenter: parent.verticalCenter }
                icon: "arrow-right"
                iconSize: 12
                padding: 3
                tip: "Show this line in Files changed"
                onClicked: root.store.openThread(root.thread.id)
            }
        }
        // A collapsed thread is one line; the code it is about comes back when it is opened.
        Column {
            visible: root.snippet.length > 0 && !threadView.collapsed
            width: parent.width
            Rectangle { width: parent.width; height: 1; color: Theme.border }
            Repeater {
                model: root.snippet
                Rectangle {
                    required property string modelData
                    width: content.width
                    height: 17
                    color: modelData.startsWith("+") ? Theme.added : modelData.startsWith("-") ? Theme.removed : "transparent"
                    Text {
                        x: 10
                        width: parent.width - 20
                        anchors.verticalCenter: parent.verticalCenter
                        text: modelData.length === 0 ? " " : modelData.slice(0, 400)
                        textFormat: Text.PlainText
                        color: Theme.text
                        font.family: Theme.monoFamily
                        font.pixelSize: 12
                        elide: Text.ElideRight
                    }
                }
            }
        }
        Rectangle { width: parent.width; height: 1; color: Theme.border }
        ThreadView {
            id: threadView
            width: parent.width
            store: root.store
            thread: root.thread
            embedded: true
        }
    }
}
