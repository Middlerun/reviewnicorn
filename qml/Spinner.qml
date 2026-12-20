import QtQuick
import Reviewnicorn.Core

// A turning circle for work in progress. It turns only while it is on screen: an animation left running
// on something hidden still makes the window redraw sixty times a second.
Icon {
    id: root
    name: "loader-circle"
    color: Theme.secondary
    RotationAnimator on rotation { running: root.visible; from: 0; to: 360; duration: 900; loops: Animation.Infinite }
}
