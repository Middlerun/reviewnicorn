import QtQuick
import QtQuick.Controls
import Reviewnicorn.Core

MenuItem {
    id: root
    property bool destructive: false
    implicitHeight: 26
    contentItem: Text {
        leftPadding: root.checkable ? 18 : 4
        text: root.text
        textFormat: Text.PlainText
        color: !root.enabled ? Theme.tertiary : root.destructive ? Theme.red : Theme.text
        font.pixelSize: 13
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }
    indicator: Icon {
        x: 6
        anchors.verticalCenter: parent.verticalCenter
        visible: root.checkable && root.checked
        name: "check"
        size: 12
        color: Theme.text
    }
    background: Rectangle {
        radius: 5
        color: root.highlighted ? Theme.fade(Theme.accent, 0.22) : "transparent"
    }
}
