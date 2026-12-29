import QtQuick
import Reviewnicorn.Core

// One line of the merge box: a status icon, what it means, and optionally something to do about it.
Item {
    id: root
    property string symbol
    property color tint: Theme.secondary
    property string title
    property string detail
    default property alias trailing: slot.data

    implicitHeight: Math.max(text.height, slot.height) + 22

    Icon { x: 14; anchors.verticalCenter: parent.verticalCenter; name: root.symbol; size: 18; color: root.tint }
    Column {
        id: text
        anchors { left: parent.left; leftMargin: 46; right: slot.left; rightMargin: 8; verticalCenter: parent.verticalCenter }
        spacing: 2
        Text { width: parent.width; text: root.title; textFormat: Text.PlainText; color: Theme.text; font.pixelSize: 13; font.weight: Font.DemiBold; wrapMode: Text.Wrap }
        Text {
            visible: root.detail.length > 0
            width: parent.width
            text: root.detail
            textFormat: Text.PlainText
            color: Theme.secondary
            font.pixelSize: 12
            wrapMode: Text.Wrap
        }
    }
    Row {
        id: slot
        anchors { right: parent.right; rightMargin: 14; verticalCenter: parent.verticalCenter }
        spacing: 8
    }
}
