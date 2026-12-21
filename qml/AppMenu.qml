import QtQuick
import QtQuick.Controls
import Reviewnicorn.Core

// A pop-up menu in the app's colours. Fill it with `AppMenuItem`s.
Menu {
    id: root
    padding: 4

    // For the button that opens this menu: a click opens it, and a click while it is open closes it.
    // A menu ignores presses on the item it belongs to, so the button has to close it itself. Where a
    // press does close it first (a menu that belongs to something else), the time check stops the same
    // click from opening it again.
    property real closedAt: 0
    onAboutToHide: closedAt = Date.now()
    function toggle(...where) {
        if (visible) close()
        else if (Date.now() - closedAt > 400) popup(...where)
    }
    background: Rectangle {
        implicitWidth: 220
        color: Theme.card
        border.color: Theme.border
        radius: 7
    }
    delegate: AppMenuItem {}
}
