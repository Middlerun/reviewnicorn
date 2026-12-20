import QtQuick
import Reviewnicorn.Core

// A branch name, set in the code font on a tinted patch.
Rectangle {
    property string name
    implicitWidth: label.implicitWidth + 12
    implicitHeight: label.implicitHeight + 4
    radius: 5
    color: Theme.fade(Theme.accent, 0.15)
    TextEdit {
        id: label
        anchors.centerIn: parent
        readOnly: true
        selectByMouse: true
        text: parent.name
        color: Theme.text
        selectionColor: Theme.textSelection
        selectedTextColor: Theme.text
        font.family: Theme.monoFamily
        font.pixelSize: 11
    }
}
