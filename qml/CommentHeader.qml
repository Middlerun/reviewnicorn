import QtQuick
import Reviewnicorn.Core

// Who wrote something and when, with an optional note of what they did ("approved these changes").
Row {
    id: root
    property var author
    property double date: 0
    property string tag
    property color tagColor: Theme.secondary

    spacing: 6
    Avatar { anchors.verticalCenter: parent.verticalCenter; user: root.author; size: 20 }
    Text {
        anchors.verticalCenter: parent.verticalCenter
        text: root.author && root.author.login ? root.author.login : "ghost"
        textFormat: Text.PlainText
        color: Theme.text
        font.pixelSize: 13
        font.weight: Font.DemiBold
    }
    Text {
        visible: root.tag.length > 0
        anchors.verticalCenter: parent.verticalCenter
        text: root.tag
        textFormat: Text.PlainText
        color: root.tagColor
        font.pixelSize: 13
        font.weight: Font.Medium
    }
    Text {
        anchors.verticalCenter: parent.verticalCenter
        text: root.date > 0 ? Helpers.relativeTime(root.date) : ""
        color: Theme.secondary
        font.pixelSize: 13
    }
}
