import QtQuick
import QtQuick.Controls
import Reviewnicorn.Core

// The PR's title, state, author and branches.
Item {
    id: root
    property var store
    readonly property var details: store.details
    readonly property var decision: ({
        APPROVED: ["Approved", Theme.green, "circle-check"],
        CHANGES_REQUESTED: ["Changes requested", Theme.red, "circle-alert"],
        REVIEW_REQUIRED: ["Review required", Theme.secondary, "circle-dashed"],
    })[details.reviewDecision]
    readonly property var state: details.state === "MERGED" ? ["Merged", Theme.purple, "git-merge"]
        : details.state === "CLOSED" ? ["Closed", Theme.red, "circle-x"]
        : details.isDraft ? ["Draft", Theme.gray, "pencil"]
        : details.isInMergeQueue ? ["Queued", Theme.orange, "clock"] : ["Open", Theme.green, "git-pull-request"]

    implicitHeight: content.height + 24

    Column {
        id: content
        x: 18
        y: 12
        width: parent.width - 36
        spacing: 6

        TextEdit {
            width: parent.width
            readOnly: true
            selectByMouse: true
            textFormat: TextEdit.RichText
            wrapMode: TextEdit.Wrap
            text: "<span style='font-weight:600'>" + root.details.title.replace(/&/g, "&amp;").replace(/</g, "&lt;") + "</span> "
                  + "<span style='color:" + Theme.secondary + "'>#" + root.details.number + "</span>"
            color: Theme.text
            selectionColor: Theme.textSelection
            selectedTextColor: Theme.text
            font.pixelSize: 20
        }
        Item {
            width: parent.width
            height: 22
            Row {
                anchors.verticalCenter: parent.verticalCenter
                spacing: 8
                Badge { anchors.verticalCenter: parent.verticalCenter; text: root.state[0]; tint: root.state[1]; icon: root.state[2]; filled: true }
                Avatar { anchors.verticalCenter: parent.verticalCenter; user: root.details.author; size: 18 }
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    text: root.details.author.login || "ghost"
                    color: Theme.text; font.pixelSize: 13; font.weight: Font.Medium
                }
                Text { anchors.verticalCenter: parent.verticalCenter; text: "wants to merge"; color: Theme.secondary; font.pixelSize: 13 }
                BranchLabel { anchors.verticalCenter: parent.verticalCenter; name: root.details.headRefName }
                Icon { anchors.verticalCenter: parent.verticalCenter; name: "arrow-right"; size: 12; color: Theme.secondary }
                BranchLabel { anchors.verticalCenter: parent.verticalCenter; name: root.details.baseRefName }
                IconButton {
                    visible: !!root.details.stack.entries
                    anchors.verticalCenter: parent.verticalCenter
                    icon: "layers"
                    text: visible ? "Stack " + root.details.stack.position + "/" + root.details.stack.entries.length : ""
                    tip: "This pull request is part of a stack. Choose another to open it."
                    onClicked: stackMenu.popup()
                    AppMenu {
                        id: stackMenu
                        Repeater {
                            model: root.details.stack.entries ? root.details.stack.entries.slice().reverse() : []
                            AppMenuItem {
                                required property var modelData
                                text: modelData.position + ". " + modelData.title + " #" + modelData.number
                                enabled: modelData.id !== root.details.id
                                onTriggered: App.open(modelData.id)
                            }
                        }
                    }
                }
                Row {
                    visible: !!root.decision
                    anchors.verticalCenter: parent.verticalCenter
                    leftPadding: 6
                    spacing: 4
                    Icon { anchors.verticalCenter: parent.verticalCenter; name: root.decision ? root.decision[2] : ""; size: 12; color: root.decision ? root.decision[1] : Theme.secondary }
                    Text {
                        text: root.decision ? root.decision[0] : ""
                        color: root.decision ? root.decision[1] : Theme.secondary
                        font.pixelSize: 11; font.weight: Font.DemiBold
                    }
                }
            }
            Row {
                anchors { right: parent.right; verticalCenter: parent.verticalCenter }
                spacing: 8
                Text { text: root.store.fileCount + " files"; color: Theme.secondary; font.pixelSize: 13 }
                Text { text: "+" + root.details.additions; color: Theme.green; font.pixelSize: 13 }
                Text { text: "−" + root.details.deletions; color: Theme.red; font.pixelSize: 13 }
            }
        }
    }
}
