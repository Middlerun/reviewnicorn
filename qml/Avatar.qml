import QtQuick
import QtQuick.Window
import Reviewnicorn.Core

// A person's picture, round. `user` is `{login, avatarUrl}`; without a picture a plain figure is shown.
Item {
    id: root
    property var user
    property real size: 20
    readonly property string url: user && user.avatarUrl ? user.avatarUrl : ""

    width: size
    height: size
    implicitWidth: size
    implicitHeight: size

    Rectangle {
        anchors.fill: parent
        radius: width / 2
        color: Theme.fade(Theme.gray, 0.3)
        visible: picture.status !== Image.Ready
        Icon {
            anchors.centerIn: parent
            name: "user"
            size: root.size * 0.6
            color: Theme.secondary
        }
    }
    Image {
        id: picture
        anchors.fill: parent
        sourceSize: Qt.size(Math.ceil(root.size * Screen.devicePixelRatio), Math.ceil(root.size * Screen.devicePixelRatio))
        source: root.url ? "image://avatar/" + encodeURIComponent(root.url) : ""
        asynchronous: true
    }
    Tip { text: root.user && root.user.login ? root.user.login : "" }
}
