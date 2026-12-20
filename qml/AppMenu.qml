import QtQuick
import QtQuick.Controls
import Reviewnicorn.Core

// A pop-up menu in the app's colours. Fill it with `AppMenuItem`s.
Menu {
    id: root
    padding: 4
    background: Rectangle {
        implicitWidth: 220
        color: Theme.card
        border.color: Theme.border
        radius: 7
    }
    delegate: AppMenuItem {}
}
