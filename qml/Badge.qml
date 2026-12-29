import QtQuick
import Reviewnicorn.Core

// A small rounded label, tinted with one colour.
Rectangle {
    id: root
    property string text
    property string icon
    property color tint: Theme.gray
    property bool filled: false
    property real fontSize: 11

    implicitWidth: row.implicitWidth + 12
    implicitHeight: row.implicitHeight + 4
    radius: height / 2
    color: filled ? tint : Theme.fade(tint, 0.16)

    Row {
        id: row
        anchors.centerIn: parent
        spacing: 3
        Icon {
            visible: root.icon.length > 0
            anchors.verticalCenter: parent.verticalCenter
            name: root.icon
            size: root.fontSize
            color: label.color
        }
        Text {
            id: label
            anchors.verticalCenter: parent.verticalCenter
            text: root.text
            textFormat: Text.PlainText
            color: root.filled ? "#ffffff" : root.tint
            font.pixelSize: root.fontSize
            font.weight: Font.DemiBold
        }
    }
}
