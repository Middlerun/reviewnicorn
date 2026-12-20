import QtQuick
import Reviewnicorn.Core

// The heading of one of the PR's logical changes: its place in the reading order, what it is, and how
// much of it has been viewed.
Item {
    id: root
    property var store
    property var group
    property bool isFirst: false
    readonly property bool allViewed: group.viewedCount === group.fileCount
    readonly property real topGap: isFirst ? 0 : 14

    implicitHeight: topGap + Math.max(24, text.height + 2) + 16 + 4

    // A rule and some air between one group and the next.
    Rectangle { visible: !root.isFirst; y: 6; width: parent.width; height: 1; color: Theme.border }

    Item {
        x: 4
        y: root.topGap + 8
        width: parent.width - 8
        height: parent.height - root.topGap - 20
        opacity: root.allViewed ? 0.7 : 1

        Rectangle {
            id: number
            width: 24; height: 24; radius: 12
            color: root.allViewed ? Theme.secondary : Theme.accent
            Text { anchors.centerIn: parent; text: root.group.number; color: "#ffffff"; font.pixelSize: 13; font.weight: Font.Bold }
        }
        Column {
            id: text
            anchors { left: number.right; leftMargin: 10; right: trailing.left; rightMargin: 12 }
            y: 2
            spacing: 3
            Text { width: parent.width; text: root.group.title; textFormat: Text.PlainText; color: Theme.text; font.pixelSize: 15; font.weight: Font.DemiBold; wrapMode: Text.Wrap }
            Text {
                visible: root.group.description.length > 0
                width: parent.width
                text: root.group.description
                textFormat: Text.PlainText
                color: Theme.secondary
                font.pixelSize: 12
                wrapMode: Text.Wrap
            }
        }
        TapHandler { gesturePolicy: TapHandler.ReleaseWithinBounds; onTapped: root.store.toggleGroup(root.group.number) }
        Tip { text: root.group.collapsed ? "Show this group's files" : "Hide this group's files" }
        Row {
            id: trailing
            anchors.right: parent.right
            spacing: 10
            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: root.group.viewedCount + " / " + root.group.fileCount + " viewed"
                color: Theme.secondary
                font.pixelSize: 11
            }
            Btn {
                text: root.allViewed ? "Mark unviewed" : "Mark viewed"
                tip: root.allViewed ? "Mark every file in this group as not viewed" : "Mark every file in this group as viewed"
                onClicked: root.store.toggleGroupViewed(root.group.number)
            }
            Icon {
                anchors.verticalCenter: parent.verticalCenter
                name: root.group.collapsed ? "chevron-right" : "chevron-down"
                size: 13
                color: Theme.secondary
            }
        }
    }
}
