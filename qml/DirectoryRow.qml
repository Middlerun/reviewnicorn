import QtQuick
import Reviewnicorn.Core

// A folder in the file tree. Clicking it folds its contents away.
Item {
    id: root
    property var store
    property var item
    readonly property var symbols: ({ risky: "triangle-alert", important: "star", routine: "circle", trivial: "circle-minus" })

    implicitHeight: 30

    Row {
        y: 4
        height: 18
        spacing: 7
        Icon { anchors.verticalCenter: parent.verticalCenter; name: root.item.collapsed ? "chevron-right" : "chevron-down"; size: 12; color: Theme.tertiary }
        Icon { anchors.verticalCenter: parent.verticalCenter; name: root.item.collapsed ? "folder" : "folder-open"; size: 14; color: Theme.fade(Theme.accent, 0.8) }
        Text {
            anchors.verticalCenter: parent.verticalCenter
            width: Math.min(implicitWidth, root.width - 160)
            text: root.item.name
            textFormat: Text.PlainText
            color: Theme.secondary
            font.family: Theme.monoFamily
            font.pixelSize: 13
            font.weight: Font.Medium
            elide: Text.ElideMiddle
        }
        Text {
            visible: root.item.collapsed
            anchors.verticalCenter: parent.verticalCenter
            text: root.item.fileCount + " files"
            color: Theme.tertiary
            font.pixelSize: 11
        }
        Icon {
            visible: root.item.collapsed && root.item.top.length > 0
            anchors.verticalCenter: parent.verticalCenter
            name: root.symbols[root.item.top] || "circle"
            size: 11
            color: Theme.category(root.item.top)
            Tip { text: "Highest category inside: " + Helpers.categoryLabel(root.item.top) }
        }
    }
    TapHandler { gesturePolicy: TapHandler.ReleaseWithinBounds; onTapped: root.store.toggleDirectory(root.item.key) }
}
