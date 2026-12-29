import QtQuick
import QtQuick.Controls
import Reviewnicorn.Core

// A pull request in the sidebar, with a pin button on hover. Rows that GitHub hasn't been asked about yet
// (one just pasted by URL, say) show only the title and repo.
Item {
    id: root
    property var row
    readonly property bool selected: App.selection === row.id
    readonly property bool hovering: hover.hovered
    // Debug aid for snapshots, which can't hover.
    readonly property bool alwaysShowPin: Helpers.debugFlag("HOVER")

    implicitHeight: content.implicitHeight + 14

    Rectangle {
        anchors.fill: parent
        radius: 7
        color: root.selected ? Theme.selected : root.hovering ? Theme.hover : "transparent"
    }
    HoverHandler { id: hover }
    TapHandler { onTapped: App.open(root.row.id) }
    TapHandler {
        acceptedButtons: Qt.RightButton
        onTapped: menu.popup()
    }

    Row {
        id: content
        x: 6
        y: 7
        width: parent.width - 12
        spacing: 8

        Avatar {
            y: 1
            user: ({ login: root.row.author, avatarUrl: root.row.avatarUrl })
            size: 22
        }
        Column {
            width: parent.width - 30
            spacing: 3

            Text {
                width: parent.width
                text: root.row.title
                textFormat: Text.PlainText
                color: Theme.text
                font.pixelSize: 13
                font.weight: Font.Medium
                wrapMode: Text.Wrap
                maximumLineCount: 2
                elide: Text.ElideRight
            }
            Row {
                width: parent.width
                spacing: 6
                clip: true
                Text { text: root.row.repo + " #" + root.row.number; textFormat: Text.PlainText; color: Theme.secondary; font.pixelSize: 11 }
                // The author's name gives way first when the row is narrow; the avatar still shows who it is.
                Text { visible: root.row.hasItem; text: root.row.author; textFormat: Text.PlainText; color: Theme.secondary; font.pixelSize: 11 }
                Text { visible: !!root.row.isDraft; text: "Draft"; color: Theme.secondary; font.pixelSize: 11; font.italic: true }
                Row {
                    visible: (root.row.stackSize || 0) > 0
                    spacing: 2
                    Icon { anchors.verticalCenter: parent.verticalCenter; name: "layers"; size: 11; color: Theme.secondary }
                    Text { text: root.row.stackPosition + "/" + root.row.stackSize; color: Theme.secondary; font.pixelSize: 11 }
                    Tip { text: "Part of a stack: " + root.row.stackPosition + " of " + root.row.stackSize }
                }
            }
            Item {
                visible: root.row.hasItem
                width: parent.width
                height: 14
                Row {
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 6
                    Text { text: (root.row.changedFiles || 0) + " files"; color: Theme.secondary; font.pixelSize: 10 }
                    Text { text: "+" + (root.row.additions || 0); color: Theme.green; font.pixelSize: 10 }
                    Text { text: "−" + (root.row.deletions || 0); color: Theme.red; font.pixelSize: 10 }
                    Icon {
                        visible: root.row.state === "MERGED"
                        anchors.verticalCenter: parent.verticalCenter
                        name: "git-merge"; size: 11; color: Theme.purple
                        Tip { text: "Merged" }
                    }
                    Icon {
                        visible: root.row.state === "CLOSED"
                        anchors.verticalCenter: parent.verticalCenter
                        name: "circle-x"; size: 11; color: Theme.red
                        Tip { text: "Closed without being merged" }
                    }
                    Icon {
                        visible: root.row.state === "OPEN" && !!root.row.isInMergeQueue
                        anchors.verticalCenter: parent.verticalCenter
                        name: "clock"; size: 11; color: Theme.orange
                        Tip { text: "In the merge queue" }
                    }
                    Icon {
                        visible: root.row.approval === "full"
                        anchors.verticalCenter: parent.verticalCenter
                        name: "circle-check"; size: 11; color: Theme.green
                        Tip { text: "Has all the approval it needs" }
                    }
                    Icon {
                        visible: root.row.approval === "mine"
                        anchors.verticalCenter: parent.verticalCenter
                        name: "user-check"; size: 11; color: Theme.green
                        Tip { text: "Approved by you, but still needs more approval" }
                    }
                }
                Text {
                    anchors { right: parent.right; verticalCenter: parent.verticalCenter }
                    text: root.row.updatedAt ? Helpers.relativeTime(root.row.updatedAt) : ""
                    color: Theme.secondary
                    font.pixelSize: 10
                }
            }
        }
    }

    // The pin button floats on hover, centred just inside the tile's top-right corner, so the text can
    // use the tile's full width.
    Rectangle {
        anchors { right: parent.right; top: parent.top; rightMargin: -7; topMargin: -7 }
        width: 22
        height: 22
        radius: 11
        color: Theme.dark ? "#55555a" : "#c9c9ce"
        visible: root.hovering || pinHover.hovered || root.alwaysShowPin
        Icon {
            anchors.centerIn: parent
            name: "pin"
            size: 12
            color: root.row.pinned ? Theme.accent : Theme.text
        }
        HoverHandler { id: pinHover; cursorShape: Qt.PointingHandCursor }
        TapHandler { onTapped: App.togglePin(root.row.id) }
        Tip { text: root.row.pinned ? "Unpin" : "Pin to the top" }
    }

    AppMenu {
        id: menu
        AppMenuItem { text: root.row.pinned ? "Unpin" : "Pin"; onTriggered: App.togglePin(root.row.id) }
        AppMenuItem {
            visible: root.row.isActive
            height: visible ? implicitHeight : 0
            text: "Dismiss from Active"
            onTriggered: App.dismissFromActive(root.row.id)
        }
        AppMenuItem {
            visible: !root.row.isActive && !root.row.isMine
            height: visible ? implicitHeight : 0
            text: "Add to Active"
            onTriggered: App.addToActive(root.row.id)
        }
        AppMenuItem {
            visible: root.row.section === "recent"
            height: visible ? implicitHeight : 0
            text: "Remove from Recent"
            onTriggered: App.removeRecent(root.row.id)
        }
    }
}
