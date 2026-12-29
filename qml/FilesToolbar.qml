import QtQuick
import Reviewnicorn.Core

// What the file list shows and how: expanding, layout, filters, and the state of the AI's work.
Item {
    id: root
    property var store
    readonly property var symbols: ({ risky: "triangle-alert", important: "star", routine: "circle", trivial: "circle-minus" })

    implicitHeight: Math.max(sections.height, aside.height) + 16

    // A titled part of the toolbar: its name above, its controls in lines below.
    component Section: Column {
        id: section
        property string title
        default property alias controls: lines.data
        spacing: 3
        Text {
            text: section.title
            textFormat: Text.PlainText
            color: Theme.secondary
            font.pixelSize: 11
            font.weight: Font.DemiBold
            // The divider from the section before. The first section on a line has none.
            Rectangle {
                visible: section.x > 0
                x: -10
                width: 1
                height: section.height
                color: Theme.border
            }
        }
        Column { id: lines; spacing: 4 }
    }
    // One line of a section's controls.
    component Line: Row { height: 26; spacing: 8 }
    // The three ways to expand or collapse files or groups.
    component Folding: Row {
        id: folding
        property string noun
        property string unviewedTip
        signal expandAll()
        signal collapseAll()
        signal expandUnviewed()
        spacing: 4
        Btn { text: "Expand"; tip: "Expand every " + folding.noun; onClicked: folding.expandAll() }
        Btn { text: "Collapse"; tip: "Collapse every " + folding.noun; onClicked: folding.collapseAll() }
        Btn { text: "Unviewed"; tip: folding.unviewedTip; onClicked: folding.expandUnviewed() }
    }

    // The sections sit side by side, and wrap onto further lines when the window is too narrow.
    Flow {
        id: sections
        x: 12
        y: 8
        width: root.width - 24 - aside.width - 12
        spacing: 9

        Section {
            title: "Files"
            rightPadding: 9
            Line {
                Folding {
                    noun: "file"
                    unviewedTip: "Expand the files you haven't viewed and collapse the rest"
                    onExpandAll: root.store.expandAll()
                    onCollapseAll: root.store.collapseAll()
                    onExpandUnviewed: root.store.expandUnviewed()
                }
                TickBox {
                    anchors.verticalCenter: parent.verticalCenter
                    text: "Riskiest first"
                    tip: "Order files and folders by category instead of by name"
                    checked: root.store.sortByAttention
                    onToggled: root.store.sortByAttention = !root.store.sortByAttention
                }
                TickBox {
                    anchors.verticalCenter: parent.verticalCenter
                    text: "De-emphasise tests"
                    tip: "Show test files small and faint, as if they were Trivial"
                    checked: Prefs.dimTests
                    onToggled: Prefs.dimTests = !Prefs.dimTests
                }
            }
            Line {
                Row {
                    anchors.verticalCenter: parent.verticalCenter
                    height: 22
                    spacing: 6
                Repeater {
                    model: ["risky", "important", "routine", "trivial"]
                    FilterChip {
                        id: chip
                        required property string modelData
                        readonly property string label: Helpers.categoryLabel(modelData)
                        title: label + " " + (root.store.categoryCounts[modelData] || 0)
                        symbol: root.symbols[modelData]
                        tint: Theme.category(modelData)
                        selected: root.store.selectedCategories.indexOf(modelData) >= 0
                        // With nothing selected every category shows, so every chip looks available.
                        dimmed: !selected && root.store.selectedCategories.length > 0
                        tip: selected ? "Stop filtering to " + label.toLowerCase() + " files"
                                      : "Show only " + label.toLowerCase() + " files (click more chips to add categories). " + Helpers.categoryHelp(modelData) + "."
                        onClicked: root.store.toggleCategory(modelData)
                    }
                }
                Rectangle { visible: root.store.ownedCount > 0; anchors.verticalCenter: parent.verticalCenter; width: 1; height: 14; color: Theme.border }
                FilterChip {
                    visible: root.store.ownedCount > 0
                    title: "Mine " + root.store.ownedCount
                    symbol: "user"
                    tint: Theme.purple
                    selected: root.store.onlyOwned
                    tip: root.store.onlyOwned ? "Show all files again" : "Show only files you are a code owner of"
                    onClicked: root.store.onlyOwned = !root.store.onlyOwned
                }
                }
                Btn {
                    visible: root.store.trivialUnviewedCount > 0
                    text: "Mark trivial viewed"
                    tip: "Mark the " + root.store.trivialUnviewedCount + " unviewed files categorised as Trivial as viewed"
                    onClicked: root.store.markTrivialViewed()
                }
            }
        }
        Section {
            title: "Groups"
            rightPadding: 9
            visible: root.store.groupCount > 1 || root.store.groupingState !== "done"
            Line {
                TickBox {
                    anchors.verticalCenter: parent.verticalCenter
                    text: "Group by change"
                    tip: "Sort the files into the logical changes this pull request is made of, in reading order"
                    checked: Prefs.groupFiles
                    onToggled: Prefs.groupFiles = !Prefs.groupFiles
                }
            }
            Line {
                Folding {
                    // Greyed out, not hidden, so the bar doesn't jump when grouping is switched.
                    enabled: Prefs.groupFiles && root.store.groupCount > 1
                    opacity: enabled ? 1 : 0.45
                    noun: "group"
                    unviewedTip: "Expand the groups that still have a file to view and collapse the rest"
                    onExpandAll: root.store.expandGroups()
                    onCollapseAll: root.store.collapseGroups()
                    onExpandUnviewed: root.store.expandUnviewedGroups()
                }
            }
        }
        Section {
            title: "Diff"
            Line {
                Segmented {
                    options: [{ value: false, label: "Unified" }, { value: true, label: "Split" }]
                    value: Prefs.splitDiff
                    onPicked: (value) => Prefs.splitDiff = value
                }
                Btn { icon: "search"; text: "Find"; tip: "Find text in the diff (Ctrl+F)"; onClicked: root.store.beginFind() }
            }
            Line {
                TickBox {
                    anchors.verticalCenter: parent.verticalCenter
                    text: "Hide whitespace"
                    tip: "Show lines that differ only in whitespace as unchanged"
                    checked: Prefs.hideWhitespace
                    onToggled: Prefs.hideWhitespace = !Prefs.hideWhitespace
                }
            }
        }
    }

    // Apart from the sections: how much has been viewed, and the state of the AI's work.
    Column {
        id: aside
        anchors { right: parent.right; rightMargin: 12 }
        y: 8
        spacing: 6
        Row {
            anchors.right: parent.right
            height: 26
            spacing: 8
            Rectangle {
                anchors.verticalCenter: parent.verticalCenter
                width: 60
                height: 5
                radius: 3
                color: Theme.fade(Theme.gray, 0.25)
                Rectangle {
                    width: parent.width * root.store.viewedCount / Math.max(root.store.fileCount, 1)
                    height: parent.height
                    radius: 3
                    color: Theme.accent
                }
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: root.store.viewedCount + " / " + root.store.fileCount + " viewed"
                color: Theme.secondary
                font.pixelSize: 12
            }
        }
        Row {
            anchors.right: parent.right
            height: 26
            spacing: 6

            Spinner { anchors.verticalCenter: parent.verticalCenter; size: 13; visible: root.store.groupingState === "working" }
            Text {
                visible: root.store.groupingState === "working"
                anchors.verticalCenter: parent.verticalCenter
                text: root.store.groupingMessage; textFormat: Text.PlainText; color: Theme.secondary; font.pixelSize: 12
            }
            Row {
                visible: root.store.groupingState === "failed"
                anchors.verticalCenter: parent.verticalCenter
                spacing: 4
                Icon { anchors.verticalCenter: parent.verticalCenter; name: "triangle-alert"; size: 12; color: Theme.red }
                Text { text: "Grouping failed"; color: Theme.red; font.pixelSize: 12 }
                Tip { text: root.store.groupingMessage }
            }
            Btn { visible: root.store.groupingState === "failed"; text: "Retry"; onClicked: root.store.startGrouping(true) }

            Spinner { anchors.verticalCenter: parent.verticalCenter; size: 13; visible: root.store.analysisState === "working" }
            Text {
                visible: root.store.analysisState === "working"
                anchors.verticalCenter: parent.verticalCenter
                text: root.store.analysisMessage; textFormat: Text.PlainText; color: Theme.secondary; font.pixelSize: 12
            }
            Row {
                visible: root.store.analysisState === "failed"
                anchors.verticalCenter: parent.verticalCenter
                spacing: 4
                Icon { anchors.verticalCenter: parent.verticalCenter; name: "triangle-alert"; size: 12; color: Theme.red }
                Text { width: Math.min(implicitWidth, 320); text: root.store.analysisMessage; textFormat: Text.PlainText; color: Theme.red; font.pixelSize: 12; elide: Text.ElideRight }
                Tip { text: root.store.analysisMessage }
            }
            Btn { visible: root.store.analysisState === "failed"; text: "Retry"; onClicked: root.store.startAnalysis(false) }
            Btn {
                visible: root.store.analysisState === "done"
                icon: "sparkles"
                text: "Re-analyse"
                tip: "Discard the summaries and categories for this PR and generate them again"
                onClicked: root.store.startAnalysis(true)
            }
        }
    }
}
