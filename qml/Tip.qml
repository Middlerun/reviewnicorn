import QtQuick
import QtQuick.Controls
import Reviewnicorn.Core

// A tooltip for whatever it is placed inside: shown after the pointer has rested there a moment.
// It takes no room of its own, so it can sit in a Row or Column: it watches its parent instead.
Item {
    id: root
    property string text
    // Set to keep the tooltip away while something else is going on, such as a drag.
    property bool hold: false
    visible: false

    HoverHandler { id: hover; parent: root.parent }
    ToolTip {
        parent: root.parent
        visible: hover.hovered && !root.hold && root.text.length > 0
        delay: 600
        text: root.text
        contentItem: Text {
            text: root.text
            textFormat: Text.PlainText
            color: Theme.dark ? "#1d1d1f" : "#ffffff"
            font.pixelSize: 12
            wrapMode: Text.Wrap
            width: Math.min(implicitWidth, 360)
        }
        background: Rectangle {
            color: Theme.dark ? "#e7e7ea" : "#333336"
            radius: 5
        }
    }
}
