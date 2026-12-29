import QtQuick
import Reviewnicorn.Core

// One check on the PR's head commit. Clicking opens its page.
Item {
    id: root
    property var check
    // Label checks that must pass before merging.
    property bool showsRequired: false
    readonly property var status: ({
        success: ["circle-check", Theme.green, "passed"],
        failure: ["circle-x", Theme.red, "failed"],
        pending: ["clock", Theme.orange, "in progress"],
        skipped: ["circle-slash", Theme.secondary, "skipped"],
        neutral: ["circle-minus", Theme.secondary, "neutral or cancelled"],
    })[check.state] || ["circle", Theme.secondary, ""]

    implicitHeight: 20

    Rectangle {
        anchors { fill: parent; margins: -3 }
        radius: 5
        color: hover.hovered && root.check.url ? Theme.hover : "transparent"
    }
    Icon { id: mark; anchors.verticalCenter: parent.verticalCenter; name: root.status[0]; size: 14; color: root.status[1] }
    Text {
        anchors { left: mark.right; leftMargin: 7; right: required.left; rightMargin: 4; verticalCenter: parent.verticalCenter }
        text: root.check.name
        textFormat: Text.PlainText
        color: root.check.state === "skipped" || root.check.state === "neutral" ? Theme.secondary : Theme.text
        font.pixelSize: 12
        elide: Text.ElideMiddle
    }
    Text {
        id: required
        anchors { right: parent.right; verticalCenter: parent.verticalCenter }
        visible: root.showsRequired && root.check.isRequired
        width: visible ? implicitWidth : 0
        text: "Required"
        color: Theme.secondary
        font.pixelSize: 11
    }
    HoverHandler { id: hover; cursorShape: root.check.url ? Qt.PointingHandCursor : Qt.ArrowCursor }
    TapHandler { enabled: !!root.check.url; onTapped: Helpers.openUrl(root.check.url) }
    Tip { text: root.check.name + ": " + root.status[2] }
}
