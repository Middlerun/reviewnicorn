import QtQuick
import Reviewnicorn.Core

// A file's row in the list: its name and size, what the AI made of it, and the Viewed box.
// How strongly it is drawn follows the file's emphasis, so the eye lands on what matters.
Item {
    id: root
    property var store
    // The file's row from the store's list.
    property var item
    readonly property bool expanded: item.expanded
    readonly property string emphasis: item.emphasis
    readonly property bool high: emphasis === "high"
    readonly property bool low: emphasis === "low"
    readonly property real nameSize: high ? 15 : low ? 11 : 13
    readonly property real summarySize: high ? 13 : low ? 11 : 12
    readonly property real verticalPadding: high ? 12 : low ? 5 : 9
    readonly property real barWidth: high ? 5 : low ? 2 : 3
    readonly property bool analysed: item.category.length > 0
    readonly property color tint: Theme.category(item.category)
    readonly property var badge: ({ added: ["A", Theme.green], removed: ["D", Theme.red], renamed: ["R", Theme.blue], copied: ["C", Theme.blue] })[item.status]
                                 || ["M", Theme.orange]
    // The directory is shown by the tree, so the header carries only the file name.
    readonly property string displayName: {
        if (!item.previousPath) return item.name
        const slash = item.previousPath.lastIndexOf("/")
        const previousDirectory = slash < 0 ? "" : item.previousPath.slice(0, slash)
        return (previousDirectory === item.directory ? item.previousPath.slice(slash + 1) : item.previousPath) + " → " + item.name
    }

    implicitHeight: content.height + verticalPadding * 2

    Rectangle {
        id: card
        anchors.fill: parent
        color: Theme.card
        border.width: 1
        border.color: Theme.border
        topLeftRadius: 8
        topRightRadius: 8
        bottomLeftRadius: root.expanded ? 0 : 8
        bottomRightRadius: root.expanded ? 0 : 8

        // Inside the border, with its corners: what the tint and the category bar are cut from.
        component Inner: Rectangle {
            width: card.width - 2
            height: card.height - 2
            topLeftRadius: card.topLeftRadius - 1
            topRightRadius: card.topRightRadius - 1
            bottomLeftRadius: Math.max(0, card.bottomLeftRadius - 1)
            bottomRightRadius: Math.max(0, card.bottomRightRadius - 1)
        }
        Inner { x: 1; y: 1; visible: root.high && root.analysed; color: Theme.fade(root.tint, 0.08) }
        // The bar is the left edge of that shape, so it curves with the card instead of poking past it.
        Item {
            visible: root.analysed
            x: 1; y: 1
            width: root.barWidth
            height: card.height - 2
            clip: true
            Inner { color: root.tint }
        }
    }
    // Taps are claimed outright, here and in the buttons on the row. A handler that only listens in
    // (the default) fires along with every other one under the pointer, so ticking Viewed, which
    // collapses the file, would also toggle it straight back open.
    TapHandler { gesturePolicy: TapHandler.ReleaseWithinBounds; onTapped: root.store.toggleExpanded(root.item.path) }
    HoverHandler { cursorShape: Qt.PointingHandCursor }

    Column {
        id: content
        x: 14
        y: root.verticalPadding
        width: parent.width - 26
        spacing: root.high ? 6 : root.low ? 2 : 5
        opacity: root.item.viewed ? 0.55 : 1

        Item {
            width: parent.width
            height: Math.max(20, name.implicitHeight)

            Row {
                id: leading
                anchors.verticalCenter: parent.verticalCenter
                spacing: 8
                Icon { anchors.verticalCenter: parent.verticalCenter; name: root.expanded ? "chevron-down" : "chevron-right"; size: 12; color: Theme.secondary }
                Rectangle {
                    anchors.verticalCenter: parent.verticalCenter
                    width: 16; height: 16; radius: 3
                    color: "transparent"
                    border.color: Theme.fade(root.badge[1], 0.6)
                    Text { anchors.centerIn: parent; text: root.badge[0]; color: root.badge[1]; font.pixelSize: 10; font.weight: Font.Bold }
                    Tip { text: root.item.status.charAt(0).toUpperCase() + root.item.status.slice(1) }
                }
                Text {
                    id: name
                    anchors.verticalCenter: parent.verticalCenter
                    width: Math.min(implicitWidth, content.width - trailing.width - 150)
                    text: root.displayName
                    textFormat: Text.PlainText
                    color: Theme.text
                    font.family: Theme.monoFamily
                    font.pixelSize: root.nameSize
                    font.weight: root.high ? Font.Bold : root.low ? Font.Normal : Font.Medium
                    elide: Text.ElideMiddle
                    Tip { text: root.item.path }
                }
                Text { anchors.verticalCenter: parent.verticalCenter; text: "+" + root.item.additions; color: Theme.green; font.pixelSize: 11 }
                Text { anchors.verticalCenter: parent.verticalCenter; text: "−" + root.item.deletions; color: Theme.red; font.pixelSize: 11 }
                Text {
                    visible: root.item.stale
                    anchors.verticalCenter: parent.verticalCenter
                    text: "updating summary…"
                    color: Theme.orange
                    font.pixelSize: 10
                    Tip { text: "This file has changed since it was analysed; its summary and category are being updated." }
                }
            }
            Row {
                id: trailing
                anchors { right: parent.right; verticalCenter: parent.verticalCenter }
                spacing: 8
                Row {
                    visible: root.item.unresolvedCount + root.item.draftCount > 0
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 3
                    Icon { anchors.verticalCenter: parent.verticalCenter; name: "message-square"; size: 12; color: Theme.secondary }
                    Text { text: root.item.unresolvedCount + root.item.draftCount; color: Theme.secondary; font.pixelSize: 11 }
                    Tip { text: "Open comment threads and pending comments on this file" }
                }
                Rectangle {
                    visible: root.item.noteCount > 0
                    anchors.verticalCenter: parent.verticalCenter
                    width: notes.implicitWidth + 12
                    height: 18
                    radius: 3
                    color: Theme.note
                    Row {
                        id: notes
                        anchors.centerIn: parent
                        spacing: 3
                        Icon { anchors.verticalCenter: parent.verticalCenter; name: "sticky-note"; size: 11; color: Theme.noteText }
                        Text { text: root.item.noteCount; color: Theme.noteText; font.pixelSize: 11; font.weight: Font.DemiBold }
                    }
                    Tip { text: root.item.noteCount === 1 ? "The AI left a note on this file" : "The AI left " + root.item.noteCount + " notes on this file" }
                }
                IconButton {
                    visible: root.item.hasPatch
                    anchors.verticalCenter: parent.verticalCenter
                    icon: "sparkles"; iconSize: 12
                    tip: "Ask Claude about this file"
                    onClicked: root.store.ask(root.item.path)
                }
                IconButton {
                    visible: root.item.hasPatch
                    anchors.verticalCenter: parent.verticalCenter
                    icon: "maximize-2"; iconSize: 12
                    tip: "View the whole file, with its changes marked"
                    onClicked: root.store.showWholeFile(root.item.path)
                }
                Badge {
                    visible: root.item.owner.length > 0
                    anchors.verticalCenter: parent.verticalCenter
                    text: "Owner"; icon: "user"; tint: Theme.purple
                    fontSize: root.low ? 10 : 11
                    Tip { text: "You are a code owner of this file, as " + root.item.owner }
                }
                CategoryBadge {
                    visible: root.analysed
                    anchors.verticalCenter: parent.verticalCenter
                    category: root.item.category
                    emphasis: root.emphasis
                }
                // The Viewed box. Its click area is padded well beyond the box and label, so a near miss
                // doesn't expand or collapse the file instead.
                Item {
                    anchors.verticalCenter: parent.verticalCenter
                    width: viewed.implicitWidth + 14
                    height: 20
                    Rectangle {
                        anchors { fill: parent; topMargin: -6; bottomMargin: -6 }
                        radius: 6
                        color: viewedHover.hovered ? Theme.hover : "transparent"
                        HoverHandler { id: viewedHover }
                        TapHandler { gesturePolicy: TapHandler.ReleaseWithinBounds; onTapped: root.store.toggleViewed(root.item.path) }
                        Tip { text: root.item.viewed ? "Mark as not viewed" : "Mark as viewed" }
                    }
                    Row {
                        id: viewed
                        anchors.centerIn: parent
                        spacing: 5
                        Icon { anchors.verticalCenter: parent.verticalCenter; name: root.item.viewed ? "square-check" : "square"; size: 15; color: root.item.viewed ? Theme.accent : Theme.secondary }
                        Text { text: "Viewed"; color: Theme.text; font.pixelSize: 12 }
                    }
                }
            }
        }
        Text {
            visible: root.analysed
            x: 44
            width: parent.width - 44
            text: root.item.summary
            textFormat: Text.PlainText
            color: root.high ? Theme.text : Theme.secondary
            font.pixelSize: root.summarySize
            wrapMode: Text.Wrap
            maximumLineCount: root.low ? 1 : 100
            elide: Text.ElideRight
        }
        Text {
            visible: !root.analysed && root.store.analysisState === "working"
            x: 44
            text: "Summarising…"
            color: Theme.tertiary
            font.pixelSize: root.summarySize
        }
    }
}
