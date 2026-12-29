import QtQuick
import Reviewnicorn.Core

// The description, the timeline, the merge box and the comment box; beside them, the stack, reviewers and checks.
Rectangle {
    id: root
    property var store
    readonly property var details: store.details
    color: Theme.canvas

    component SideHeading: Item {
        property string title
        property string detail
        width: parent.width
        height: 16
        Text { text: parent.title; textFormat: Text.PlainText; color: Theme.secondary; font.pixelSize: 12; font.weight: Font.DemiBold }
        Text { anchors.right: parent.right; text: parent.detail; textFormat: Text.PlainText; color: Theme.secondary; font.pixelSize: 11 }
    }

    // A submitted review in the timeline: its verdict, its summary comment, and the inline threads it started.
    component ReviewBlock: Column {
        id: block
        property var item
        readonly property var verdict: ({
            APPROVED: ["circle-check", Theme.green, "approved these changes"],
            CHANGES_REQUESTED: ["circle-alert", Theme.red, "requested changes"],
            DISMISSED: ["circle-minus", Theme.secondary, "left a review that was dismissed"],
        })[item.reviewState] || ["eye", Theme.secondary, "reviewed"]
        spacing: 10
        Row {
            spacing: 8
            Item { width: 22; height: 20; Icon { anchors.centerIn: parent; name: block.verdict[0]; size: 15; color: block.verdict[1] } }
            CommentHeader { author: block.item.author; date: block.item.date; tag: block.verdict[2]; tagColor: block.verdict[1] }
        }
        Card {
            visible: block.item.bodyHTML.length > 0
            x: 30
            width: parent.width - 30
            implicitHeight: reviewBody.height + 28
            CommentBody { id: reviewBody; x: 14; y: 14; width: parent.width - 28; store: root.store; html: block.item.bodyHTML; meta: block.item.meta }
        }
        Repeater {
            model: block.item.threads
            ConversationThread {
                required property var modelData
                x: 30
                width: block.width - 30
                store: root.store
                thread: modelData
            }
        }
    }

    component CommitsBlock: Column {
        id: block
        property var item
        spacing: 7
        Repeater {
            model: block.item.commits
            Item {
                id: commit
                required property var modelData
                width: block.width
                height: 18
                Item { id: dot; width: 22; height: parent.height; Icon { anchors.centerIn: parent; name: "git-commit-horizontal"; size: 12; color: Theme.tertiary } }
                Avatar { id: who; anchors { left: dot.right; leftMargin: 8; verticalCenter: parent.verticalCenter } user: commit.modelData.author.login ? commit.modelData.author : { login: commit.modelData.authorName }; size: 16 }
                Text {
                    anchors { left: who.right; leftMargin: 8; right: trailing.left; rightMargin: 8; verticalCenter: parent.verticalCenter }
                    text: commit.modelData.headline
                    textFormat: Text.PlainText
                    color: Theme.secondary
                    font.pixelSize: 13
                    elide: Text.ElideRight
                }
                Row {
                    id: trailing
                    anchors { right: parent.right; verticalCenter: parent.verticalCenter }
                    spacing: 8
                    Icon {
                        visible: commit.modelData.checks.length > 0
                        anchors.verticalCenter: parent.verticalCenter
                        name: commit.modelData.checks === "success" ? "check" : commit.modelData.checks === "failure" ? "x" : "circle"
                        size: 11
                        color: commit.modelData.checks === "success" ? Theme.green : commit.modelData.checks === "failure" ? Theme.red : Theme.orange
                        Tip { text: commit.modelData.checks === "success" ? "Checks passed" : commit.modelData.checks === "failure" ? "Checks failed" : "Checks in progress" }
                    }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: commit.modelData.abbreviatedOID
                        color: Theme.accent
                        font.family: Theme.monoFamily
                        font.pixelSize: 11
                        font.underline: oidHover.hovered
                        HoverHandler { id: oidHover; cursorShape: Qt.PointingHandCursor }
                        TapHandler { onTapped: Helpers.openUrl(commit.modelData.url) }
                    }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        width: Math.max(80, implicitWidth)
                        horizontalAlignment: Text.AlignRight
                        text: Helpers.relativeTime(commit.modelData.date)
                        color: Theme.tertiary
                        font.pixelSize: 11
                    }
                }
            }
        }
    }

    component EventRow: Row {
        property var item
        spacing: 8
        Item { width: 22; height: 18; Icon { anchors.centerIn: parent; name: parent.parent.item.icon; size: 12; color: Theme.secondary } }
        Avatar { anchors.verticalCenter: parent.verticalCenter; user: item.actor; size: 16 }
        Text { text: item.actor.login || "ghost"; textFormat: Text.PlainText; color: Theme.text; font.pixelSize: 13; font.weight: Font.Medium }
        Text { text: item.text; textFormat: Text.PlainText; color: Theme.secondary; font.pixelSize: 13 }
        Text { text: Helpers.relativeTime(item.date); textFormat: Text.PlainText; color: Theme.tertiary; font.pixelSize: 13 }
    }

    ScrollPane {
        id: main
        anchors { left: parent.left; right: sideRule.left; top: parent.top; bottom: parent.bottom }
        contentHeight: column.height + 36

        // Dev aid: start at the bottom, so a window snapshot shows the merge box and comment box.
        Timer {
            interval: 1500
            running: Helpers.debugFlag("BOTTOM")
            onTriggered: main.scrollTo(main.contentHeight)
        }

        Column {
            id: column
            x: Math.max(18, (main.width - width) / 2)
            y: 18
            width: Math.min(920, main.width) - 36
            spacing: 14

            // Dev aid: lets a window snapshot show the timeline without scrolling past a long description.
            CommentCard {
                visible: !Helpers.debugFlag("HIDE_DESCRIPTION")
                width: parent.width
                store: root.store
                author: root.details.author
                date: root.details.createdAt
                html: root.details.bodyHTML.length === 0 ? "<p><em>No description provided.</em></p>" : root.details.bodyHTML
                meta: root.details.descriptionMeta
            }
            Repeater {
                model: root.store.timeline
                Item {
                    id: entry
                    required property var item
                    width: column.width
                    height: shown.height
                    Loader {
                    id: shown
                    width: parent.width
                    sourceComponent: entry.item.kind === "comment" ? comment : entry.item.kind === "review" ? review
                                   : entry.item.kind === "commits" ? commits : event
                    Component {
                        id: comment
                        CommentCard { store: root.store; author: entry.item.author; date: entry.item.date; html: entry.item.bodyHTML; meta: entry.item.meta }
                    }
                    Component { id: review; ReviewBlock { item: entry.item } }
                    Component { id: commits; CommitsBlock { item: entry.item } }
                    Component { id: event; EventRow { item: entry.item } }
                    }
                }
            }
            Item { width: 1; height: 1 }
            MergeBox { width: parent.width; store: root.store }
            CommentBox { width: parent.width; store: root.store }
        }
    }

    Rectangle { id: sideRule; anchors { right: side.left; top: parent.top; bottom: parent.bottom } width: 1; color: Theme.border }

    ScrollPane {
        id: side
        anchors { right: parent.right; top: parent.top; bottom: parent.bottom }
        width: 290
        contentHeight: sideColumn.height + 32

        Column {
            id: sideColumn
            x: 16
            y: 16
            width: side.width - 32
            spacing: 22

            // The stack a PR belongs to, top of the stack first, ending at the branch the stack targets.
            Column {
                id: stack
                readonly property var info: root.details.stack
                visible: !!info.entries
                width: parent.width
                spacing: 6
                SideHeading { title: "Stack"; detail: stack.visible ? stack.info.position + " of " + stack.info.entries.length : "" }
                Repeater {
                    model: stack.visible ? stack.info.entries.slice().reverse() : []
                    Item {
                        id: entry
                        required property var modelData
                        readonly property bool isCurrent: modelData.id === root.details.id
                        width: stack.width
                        height: label.height
                        Rectangle {
                            anchors { fill: parent; margins: -4 }
                            radius: 5
                            color: entryHover.hovered && !entry.isCurrent ? Theme.hover : "transparent"
                        }
                        Rectangle {
                            id: position
                            width: 18; height: 18; radius: 9
                            color: entry.isCurrent ? Theme.accent : Theme.fade(Theme.gray, 0.18)
                            Text {
                                anchors.centerIn: parent
                                text: entry.modelData.position
                                color: entry.isCurrent ? "#ffffff" : Theme.secondary
                                font.pixelSize: 11; font.weight: Font.Bold
                            }
                        }
                        Column {
                            id: label
                            anchors { left: position.right; leftMargin: 7; right: parent.right }
                            spacing: 1
                            Text {
                                width: parent.width
                                text: entry.modelData.title
                                textFormat: Text.PlainText
                                color: Theme.text
                                font.pixelSize: 13
                                font.weight: entry.isCurrent ? Font.DemiBold : Font.Normal
                                wrapMode: Text.Wrap
                                maximumLineCount: 2
                                elide: Text.ElideRight
                            }
                            Text {
                                text: "#" + entry.modelData.number + " · " + (entry.modelData.state === "MERGED" ? "Merged"
                                    : entry.modelData.state === "CLOSED" ? "Closed" : entry.modelData.isDraft ? "Draft" : "Open")
                                color: Theme.secondary
                                font.pixelSize: 11
                            }
                        }
                        HoverHandler { id: entryHover; cursorShape: entry.isCurrent ? Qt.ArrowCursor : Qt.PointingHandCursor }
                        TapHandler { enabled: !entry.isCurrent; onTapped: App.open(entry.modelData.id) }
                        Tip { text: entry.isCurrent ? "This pull request" : "Open #" + entry.modelData.number }
                    }
                }
                Row {
                    spacing: 7
                    Item { width: 18; height: 18; Icon { anchors.centerIn: parent; name: "corner-down-right"; size: 12; color: Theme.tertiary } }
                    BranchLabel { name: stack.visible ? stack.info.baseRefName : "" }
                }
            }

            Column {
                id: reviewers
                width: parent.width
                spacing: 9
                // GitHub keeps a code-owner request after the files that caused it leave the PR, and after a
                // co-owner approves them, so the request alone isn't enough: the reviewer must own a file that
                // still lacks an owner's approval.
                function needsOwnerApproval(reviewer) {
                    if (!reviewer.asCodeOwner) return false
                    if (!root.store.ownersKnown || !reviewer.ownerHandle) return true
                    return root.store.outstandingOwners.indexOf(reviewer.ownerHandle) >= 0
                }
                readonly property var statuses: ({
                    approved: ["circle-check", Theme.green, "Approved"],
                    changesRequested: ["circle-alert", Theme.red, "Requested changes"],
                    commented: ["message-square", Theme.secondary, "Left review comments"],
                    dismissed: ["circle-minus", Theme.secondary, "Review dismissed"],
                    pending: ["circle-dot", Theme.orange, "Awaiting review"],
                })
                SideHeading { title: "Reviewers" }
                Text { visible: root.details.reviewers.length === 0; text: "No reviews yet"; color: Theme.tertiary; font.pixelSize: 13 }
                Repeater {
                    model: root.details.reviewers
                    Item {
                        id: reviewer
                        required property var modelData
                        readonly property var status: reviewers.statuses[modelData.state]
                        width: reviewers.width
                        height: 20
                        Avatar { id: face; visible: !!reviewer.modelData.avatarUrl; user: reviewer.modelData; size: 20 }
                        Icon { visible: !reviewer.modelData.avatarUrl; x: 1; anchors.verticalCenter: parent.verticalCenter; name: "users"; size: 18; color: Theme.secondary }
                        Text {
                            anchors { left: parent.left; leftMargin: 27; right: marks.left; rightMargin: 4; verticalCenter: parent.verticalCenter }
                            text: reviewer.modelData.login
                            textFormat: Text.PlainText
                            color: Theme.text
                            font.pixelSize: 13
                            elide: Text.ElideMiddle
                        }
                        Row {
                            id: marks
                            anchors { right: parent.right; verticalCenter: parent.verticalCenter }
                            spacing: 6
                            Icon {
                                visible: reviewers.needsOwnerApproval(reviewer.modelData)
                                name: "shield"; size: 14; color: Theme.secondary
                                Tip { text: "Code owner: their approval is still needed" }
                            }
                            Icon {
                                name: reviewer.status[0]; size: 14; color: reviewer.status[1]
                                Tip { text: reviewer.status[2] }
                            }
                        }
                    }
                }
            }

            Column {
                id: checks
                width: parent.width
                spacing: 8
                readonly property string summary: {
                    const list = root.details.checks
                    if (list.length === 0) return ""
                    const count = (state) => list.filter((check) => check.state === state).length
                    const parts = []
                    if (count("failure") > 0) parts.push(count("failure") + " failing")
                    if (count("pending") > 0) parts.push(count("pending") + " pending")
                    if (count("success") > 0) parts.push(count("success") + " passed")
                    return parts.length === 0 ? list.length + " checks" : parts.join(", ")
                }
                SideHeading { title: "Checks"; detail: checks.summary }
                Text { visible: root.details.checks.length === 0; text: "No checks"; color: Theme.tertiary; font.pixelSize: 13 }
                // Sorted with failures first, then pending, passed, and skipped last.
                Repeater {
                    model: root.details.checks
                    CheckItem { required property var modelData; width: checks.width; check: modelData }
                }
            }
        }
    }
}
