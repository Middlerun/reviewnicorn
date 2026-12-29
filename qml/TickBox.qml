import QtQuick
import Reviewnicorn.Core

// A tick box with a label beside it.
Item {
    id: root
    property bool checked: false
    property string text
    property string tip
    property color color: Theme.text
    signal toggled()

    implicitWidth: row.implicitWidth
    implicitHeight: row.implicitHeight

    Row {
        id: row
        spacing: 5
        Icon {
            anchors.verticalCenter: parent.verticalCenter
            name: root.checked ? "square-check" : "square"
            size: 15
            color: root.checked ? Theme.accent : Theme.secondary
        }
        Text {
            anchors.verticalCenter: parent.verticalCenter
            text: root.text
            textFormat: Text.PlainText
            color: root.color
            font.pixelSize: 12
        }
    }
    TapHandler { onTapped: root.toggled() }
    Tip { text: root.tip }
}
