import QtQuick
import Reviewnicorn.Core

// A row of choices of which one is picked. `options` is a list of `{value, label, icon, tip}`.
Rectangle {
    id: root
    property var options: []
    property var value
    signal picked(var value)

    implicitWidth: row.implicitWidth + 4
    implicitHeight: 26
    radius: 6
    color: Theme.fade(Theme.gray, 0.16)

    Row {
        id: row
        anchors.centerIn: parent
        Repeater {
            model: root.options
            Rectangle {
                id: option
                required property var modelData
                readonly property bool current: root.value === modelData.value
                width: content.implicitWidth + 18
                height: 22
                radius: 5
                color: current ? Theme.card : "transparent"
                border.width: current ? 1 : 0
                border.color: Theme.border
                Row {
                    id: content
                    anchors.centerIn: parent
                    spacing: 4
                    Icon {
                        visible: !!option.modelData.icon
                        anchors.verticalCenter: parent.verticalCenter
                        name: option.modelData.icon || ""
                        size: 13
                        color: option.current ? Theme.text : Theme.secondary
                    }
                    Text {
                        visible: !!option.modelData.label
                        anchors.verticalCenter: parent.verticalCenter
                        text: option.modelData.label || ""
                        textFormat: Text.PlainText
                        color: option.current ? Theme.text : Theme.secondary
                        font.pixelSize: 12
                        font.weight: Font.Medium
                    }
                }
                TapHandler { onTapped: root.picked(option.modelData.value) }
                Tip { text: option.modelData.tip || "" }
            }
        }
    }
}
