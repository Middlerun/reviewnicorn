import QtQuick
import Reviewnicorn.Core

// What the file list shows and how: expanding, layout, filters, and the state of the AI's work.
Item {
    id: root
    property var store
    readonly property var symbols: ({ risky: "triangle-alert", important: "star", routine: "circle", trivial: "circle-minus" })

    implicitHeight: 68

    Row {
        x: 12
        y: 8
        height: 26
        spacing: 8
        Btn { text: "Expand all"; onClicked: root.store.expandAll() }
        Btn { text: "Collapse all"; onClicked: root.store.collapseAll() }
        Btn { text: "Expand unviewed"; onClicked: root.store.expandUnviewed() }
        Item { width: 1; height: 1 }
        Segmented {
            options: [{ value: false, label: "Unified" }, { value: true, label: "Split" }]
            value: Prefs.splitDiff
            onPicked: (value) => Prefs.splitDiff = value
        }
        TickBox {
            anchors.verticalCenter: parent.verticalCenter
            text: "Hide whitespace"
            tip: "Show lines that differ only in whitespace as unchanged"
            checked: Prefs.hideWhitespace
            onToggled: Prefs.hideWhitespace = !Prefs.hideWhitespace
        }
        Btn { icon: "search"; text: "Find"; tip: "Find text in the diff (Ctrl+F)"; onClicked: root.store.beginFind() }
    }
    Row {
        anchors { right: parent.right; rightMargin: 12 }
        y: 8
        height: 26
        spacing: 8
        Btn {
            visible: root.store.trivialUnviewedCount > 0
            text: "Mark " + root.store.trivialUnviewedCount + " trivial viewed"
            tip: "Mark every file categorised as Trivial as viewed"
            onClicked: root.store.markTrivialViewed()
        }
        Rectangle {
            anchors.verticalCenter: parent.verticalCenter
            width: 90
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
        x: 12
        y: 40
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
        Item { width: 4; height: 1 }
        TickBox {
            visible: root.store.groupCount > 1 || root.store.groupingState !== "done"
            anchors.verticalCenter: parent.verticalCenter
            text: "Group by change"
            tip: "Sort the files into the logical changes this pull request is made of, in reading order"
            checked: Prefs.groupFiles
            onToggled: Prefs.groupFiles = !Prefs.groupFiles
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
    Row {
        anchors { right: parent.right; rightMargin: 12 }
        y: 38
        height: 26
        spacing: 6

        Spinner { anchors.verticalCenter: parent.verticalCenter; size: 13; visible: root.store.groupingState === "working" }
        Text {
            visible: root.store.groupingState === "working"
            anchors.verticalCenter: parent.verticalCenter
            text: root.store.groupingMessage; color: Theme.secondary; font.pixelSize: 12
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
            text: root.store.analysisMessage; color: Theme.secondary; font.pixelSize: 12
        }
        Row {
            visible: root.store.analysisState === "failed"
            anchors.verticalCenter: parent.verticalCenter
            spacing: 4
            Icon { anchors.verticalCenter: parent.verticalCenter; name: "triangle-alert"; size: 12; color: Theme.red }
            Text { width: Math.min(implicitWidth, 320); text: root.store.analysisMessage; color: Theme.red; font.pixelSize: 12; elide: Text.ElideRight }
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
