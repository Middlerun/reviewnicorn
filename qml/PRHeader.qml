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

    // One piece of the line under the title.
    component Cell: Item {
        default property alias content: holder.data
        width: holder.childrenRect.width
        height: 22
        Item { id: holder; anchors.fill: parent }
    }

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
            height: line.height
            // Wraps when the branch names are long, staying clear of the counts at the right. Each piece
            // sits in a cell of one height, which is what centres them on their line.
            Flow {
                id: line
                width: parent.width - counts.width - 16
                spacing: 8
                Cell {
                    Badge { anchors.verticalCenter: parent.verticalCenter; text: root.state[0]; tint: root.state[1]; icon: root.state[2]; filled: true }
                }
                Cell {
                    Avatar { anchors.verticalCenter: parent.verticalCenter; user: root.details.author; size: 18 }
                }
                Cell {
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: root.details.author.login || "ghost"
                        textFormat: Text.PlainText
                        color: Theme.text; font.pixelSize: 13; font.weight: Font.Medium
                    }
                }
                Cell {
                    Text { anchors.verticalCenter: parent.verticalCenter; text: "wants to merge"; color: Theme.secondary; font.pixelSize: 13 }
                }
                Cell {
                    BranchLabel { anchors.verticalCenter: parent.verticalCenter; name: root.details.headRefName }
                }
                Cell {
                    Icon { anchors.verticalCenter: parent.verticalCenter; name: "arrow-right"; size: 12; color: Theme.secondary }
                }
                Cell {
                    BranchLabel { anchors.verticalCenter: parent.verticalCenter; name: root.details.baseRefName }
                }
                Cell { visible: !!root.details.stack.entries;
                    IconButton {
                        visible: !!root.details.stack.entries
                        anchors.verticalCenter: parent.verticalCenter
                        icon: "layers"
                        text: visible ? "Stack " + root.details.stack.position + "/" + root.details.stack.entries.length : ""
                        tip: "This pull request is part of a stack. Choose another to open it."
                        onClicked: stackMenu.toggle()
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
                }
                Cell { visible: !!root.decision;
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
            }
            Row {
                id: counts
                anchors.right: parent.right
                height: 22
                topPadding: 3
                spacing: 8
                Text { text: root.store.fileCount + " files"; color: Theme.secondary; font.pixelSize: 13 }
                Text { text: "+" + root.details.additions; color: Theme.green; font.pixelSize: 13 }
                Text { text: "−" + root.details.deletions; color: Theme.red; font.pixelSize: 13 }
            }
        }
    }
}
