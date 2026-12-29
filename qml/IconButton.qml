import QtQuick
import Reviewnicorn.Core

// A borderless button: an icon, a label, or both. It lights up under the pointer.
Item {
    id: root
    property string icon
    property string text
    property string tip
    property color color: Theme.secondary
    property real iconSize: 14
    property real fontSize: 12
    property bool bold: false
    property bool active: false
    property bool busy: false
    property real padding: 5
    readonly property bool hovered: hover.hovered
    signal clicked(var mouse)

    implicitWidth: row.implicitWidth + padding * 2
    implicitHeight: Math.max(row.implicitHeight, iconSize) + padding * 2
    opacity: enabled ? 1 : 0.4

    Rectangle {
        anchors.fill: parent
        radius: 5
        color: root.active ? Theme.fade(Theme.accent, 0.18) : hover.hovered && root.enabled ? Theme.hover : "transparent"
    }
    Row {
        id: row
        anchors.centerIn: parent
        spacing: 4
        Icon {
            visible: root.icon.length > 0
            anchors.verticalCenter: parent.verticalCenter
            name: root.busy ? "loader-circle" : root.icon
            size: root.iconSize
            color: root.active ? Theme.accent : root.color
            RotationAnimator on rotation {
                running: root.busy
                from: 0
                to: 360
                duration: 900
                loops: Animation.Infinite
            }
        }
        Text {
            visible: root.text.length > 0
            anchors.verticalCenter: parent.verticalCenter
            text: root.text
            textFormat: Text.PlainText
            color: root.active ? Theme.accent : root.color
            font.pixelSize: root.fontSize
            font.weight: root.bold ? Font.DemiBold : Font.Medium
        }
    }
    HoverHandler {
        id: hover
        cursorShape: root.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
    }
    TapHandler {
        // Claimed outright, so a button on a row that is itself clickable doesn't also click the row.
        gesturePolicy: TapHandler.ReleaseWithinBounds
        enabled: root.enabled && !root.busy
        onTapped: (point) => root.clicked(point)
    }
    Tip { text: root.tip }
}
