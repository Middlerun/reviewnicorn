import QtQuick
import QtQuick.Controls
import Reviewnicorn.Core

// A vertically scrolling area for mouse and trackpad. Dragging with the mouse is left to whatever is
// inside it, so text can be selected.
Flickable {
    id: root
    clip: true
    interactive: false
    boundsBehavior: Flickable.StopAtBounds
    contentWidth: width

    // How far one notch of a mouse wheel scrolls: the system's lines-per-notch setting (3 by default),
    // at a generous line height, which comes to about eight lines of a diff.
    readonly property real notch: Application.styleHints.wheelScrollLines * 48

    // Where the reader left the view. Content that is rebuilt, after a reply or a reload, can be shorter
    // for a moment, which pushes the view up to fit; once the content is back the view returns here.
    // Only when things have stayed put for a while is wherever the view ended up taken as the new place.
    property real wanted: 0

    function fitted(y) { return Math.max(0, Math.min(y, Math.max(0, contentHeight - height))) }
    function scrollBy(delta) { scrollTo(contentY + delta) }
    function scrollTo(y) {
        contentY = fitted(y)
        wanted = contentY
    }
    function restore() {
        // Content that shrinks must not leave the view looking past its end, either.
        const y = fitted(wanted)
        if (y !== contentY) contentY = y
        settle.restart()
    }

    onContentHeightChanged: restore()
    onHeightChanged: restore()
    // Dragging the scroll bar moves the view without going through scrollTo.
    onContentYChanged: if (ScrollBar.vertical.pressed) wanted = contentY
    Timer { id: settle; interval: 400; onTriggered: root.wanted = root.contentY }

    WheelHandler {
        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
        onWheel: (event) => {
            // A trackpad gesture comes in phases and says how many pixels to move. A wheel has no phases
            // and says how far it turned, 120 to a notch. On Wayland a wheel reports pixels as well, but
            // only a token 15 or so a notch, so those are not to be trusted for a wheel.
            const gesture = event.phase !== Qt.NoScrollPhase && event.pixelDelta.y !== 0
            const delta = gesture ? event.pixelDelta.y : event.angleDelta.y / 120 * root.notch
            root.scrollBy(-delta)
            event.accepted = true
        }
    }
    ScrollBar.vertical: ScrollBar {
        policy: root.contentHeight > root.height ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
        minimumSize: 0.04
        contentItem: Rectangle {
            implicitWidth: 8
            radius: 4
            color: Theme.fade(Theme.gray, parent.pressed ? 0.8 : parent.hovered ? 0.65 : 0.4)
        }
        background: Item { implicitWidth: 12 }
    }
}
