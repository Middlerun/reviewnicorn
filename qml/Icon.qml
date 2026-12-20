import QtQuick
import QtQuick.Window
import Reviewnicorn.Core

// One of the bundled line icons, drawn in any colour.
Image {
    id: root
    property string name
    property color color: Theme.text
    property real size: 14

    width: size
    height: size
    opacity: color.a
    sourceSize: Qt.size(Math.ceil(size * Screen.devicePixelRatio), Math.ceil(size * Screen.devicePixelRatio))
    // The colour travels in the address as rrggbb; its opacity is applied to the whole image instead.
    source: name ? "image://icon/" + name + "/" + Qt.rgba(color.r, color.g, color.b, 1).toString().slice(1) : ""
    smooth: true
}
