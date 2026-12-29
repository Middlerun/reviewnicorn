import QtQuick
import Reviewnicorn.Core

// A push button. `primary` fills it with the accent colour; `destructive` makes its label red.
Item {
    id: root
    property string text
    property string icon
    property string tip
    property bool primary: false
    property bool destructive: false
    property bool busy: false
    property color tint: Theme.accent
    signal clicked()

    implicitWidth: row.implicitWidth + 22
    implicitHeight: 26
    opacity: enabled ? 1 : 0.45

    Rectangle {
        anchors.fill: parent
        radius: 6
        color: root.primary ? (hover.hovered && root.enabled ? Qt.lighter(root.tint, 1.12) : root.tint)
                            : hover.hovered && root.enabled ? Theme.fade(Theme.gray, 0.28) : Theme.fade(Theme.gray, 0.16)
        border.width: root.primary ? 0 : 1
        border.color: Theme.border
    }
    Row {
        id: row
        anchors.centerIn: parent
        spacing: 5
        Icon {
            visible: root.icon.length > 0 || root.busy
            anchors.verticalCenter: parent.verticalCenter
            name: root.busy ? "loader-circle" : root.icon
            size: 13
            color: label.color
            RotationAnimator on rotation {
                running: root.busy
                from: 0
                to: 360
                duration: 900
                loops: Animation.Infinite
            }
        }
        Text {
            id: label
            anchors.verticalCenter: parent.verticalCenter
            text: root.text
            textFormat: Text.PlainText
            color: root.primary ? Theme.onAccent : root.destructive ? Theme.red : Theme.text
            font.pixelSize: 13
            font.weight: Font.Medium
        }
    }
    HoverHandler { id: hover }
    TapHandler {
        // Claimed outright, so a button on a row that is itself clickable doesn't also click the row.
        gesturePolicy: TapHandler.ReleaseWithinBounds
        enabled: root.enabled && !root.busy
        onTapped: root.clicked()
    }
    Tip { text: root.tip }
}
