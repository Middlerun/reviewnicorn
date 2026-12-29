import QtQuick
import Reviewnicorn.Core

// A capsule toggle used for the file filters: tinted when idle, solid when selected.
Rectangle {
    id: root
    property string title
    property string symbol
    property color tint: Theme.gray
    property bool selected: false
    property bool dimmed: false
    property string tip
    readonly property color ink: selected ? "#ffffff" : dimmed ? Theme.secondary : tint
    signal clicked()

    implicitWidth: row.implicitWidth + 16
    implicitHeight: 22
    radius: 11
    color: selected ? tint : Theme.fade(dimmed ? Theme.secondary : tint, (dimmed ? 0.08 : 0.15) + (hover.hovered ? 0.1 : 0))

    Row {
        id: row
        anchors.centerIn: parent
        spacing: 4
        Icon { anchors.verticalCenter: parent.verticalCenter; name: root.symbol; size: 11; color: root.ink }
        Text { anchors.verticalCenter: parent.verticalCenter; text: root.title; textFormat: Text.PlainText; color: root.ink; font.pixelSize: 11; font.weight: Font.DemiBold }
    }
    HoverHandler { id: hover }
    TapHandler { onTapped: root.clicked() }
    Tip { text: root.tip }
}
