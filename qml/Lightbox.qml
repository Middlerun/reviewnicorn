import QtQuick
import QtQuick.Controls
import Reviewnicorn.Core

// A picture from a description or comment, shown large over the window. A click or Escape closes it.
Popup {
    id: root
    // The picture's address, and the link it was reached by (for the right-click menu).
    property string image
    property string link
    signal menuRequested(real x, real y)

    function show(image, link) {
        root.image = image
        root.link = link
        // From what the text already fetched; failing that, straight from its address.
        picture.source = "image://picture/" + encodeURIComponent(image)
        open()
    }

    parent: Overlay.overlay
    width: parent ? parent.width : 0
    height: parent ? parent.height : 0
    padding: 32
    modal: true
    focus: true
    closePolicy: Popup.CloseOnEscape
    background: Rectangle { color: Qt.rgba(0, 0, 0, 0.82) }
    Overlay.modal: Item {}
    onClosed: picture.source = ""

    contentItem: Item {
        Image {
            id: picture
            anchors.centerIn: parent
            // Never larger than it is, and never larger than the window.
            readonly property real fit: implicitWidth > 0 ? Math.min(1, parent.width / implicitWidth, parent.height / implicitHeight) : 1
            width: implicitWidth * fit
            height: implicitHeight * fit
            fillMode: Image.PreserveAspectFit
            smooth: true
            mipmap: true
            cache: false
            onStatusChanged: if (status === Image.Error && root.image && source.toString().startsWith("image://picture/")) source = root.image
        }
        Spinner {
            anchors.centerIn: parent
            visible: picture.status === Image.Loading
        }
        Text {
            anchors.centerIn: parent
            visible: picture.status === Image.Error
            text: "This picture couldn't be loaded."
            color: "white"
            font.pixelSize: 13
        }
        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.LeftButton | Qt.RightButton
            onClicked: (mouse) => {
                if (mouse.button === Qt.RightButton) root.menuRequested(mouse.x, mouse.y)
                else root.close()
            }
        }
    }
}
