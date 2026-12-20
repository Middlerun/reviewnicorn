import QtQuick
import QtQuick.Controls
import Reviewnicorn.Core

// A text box for a line or more of plain text, drawn in the app's colours.
TextArea {
    id: root
    property bool monospace: false

    color: Theme.text
    placeholderTextColor: Theme.tertiary
    selectionColor: Theme.textSelection
    selectedTextColor: Theme.text
    font.pixelSize: 13
    font.family: monospace ? Theme.monoFamily : Qt.application.font.family
    wrapMode: TextArea.Wrap
    selectByMouse: true
    padding: 7
    background: Rectangle {
        color: Theme.field
        radius: 6
        border.width: 1
        border.color: root.activeFocus ? Theme.accent : Theme.border
    }
}
