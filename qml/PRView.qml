import QtQuick
import QtQuick.Controls
import Reviewnicorn.Core

// One pull request: a bar of controls, its header, and the Conversation or Files tab.
Item {
    id: root
    property var store
    // Kept by the app, so the back and forward buttons can return to it.
    readonly property string tab: App.tab
    property bool copiedLink: false
    readonly property bool loaded: store.loadState === "loaded"
    readonly property bool viewerApproved: {
        const details = root.store.details
        if (!details || !details.viewerLogin || !details.reviewers) return false
        const me = details.viewerLogin.toLowerCase()
        return details.reviewers.some((reviewer) => (reviewer.login || "").toLowerCase() === me && reviewer.state === "approved")
    }

    Component.onCompleted: store.loadIfNeeded()

    Connections {
        target: root.store
        // Find works on the diff, so asking for it brings the diff forward.
        function onFindVisibleChanged() { if (root.store.findVisible) App.tab = "files" }
        // A thread's file link also needs the diff in front.
        function onLineTargetChanged() { if (root.store.lineTarget.path) App.tab = "files" }
    }

    // The page everything below the bar sits on, also while the pull request is loading.
    Rectangle { anchors.fill: parent; color: Theme.canvas }

    Rectangle {
        id: bar
        anchors { left: parent.left; right: parent.right; top: parent.top }
        height: 40
        color: Theme.panel

        Text {
            anchors { left: parent.left; leftMargin: 18; verticalCenter: parent.verticalCenter }
            text: root.store.refId
            textFormat: Text.PlainText
            color: Theme.secondary
            font.pixelSize: 12
        }
        Segmented {
            anchors.centerIn: parent
            options: [{ value: "conversation", label: "Conversation" }, { value: "files", label: "Files changed" }]
            value: root.tab
            onPicked: (value) => App.tab = value
        }
        Row {
            anchors { right: parent.right; rightMargin: 12; verticalCenter: parent.verticalCenter }
            spacing: 2
            IconButton {
                anchors.verticalCenter: parent.verticalCenter
                icon: "pin"
                active: App.selectionPinned
                color: Theme.text
                tip: App.selectionPinned ? "Unpin from the sidebar" : "Pin to the sidebar"
                onClicked: App.togglePin(root.store.refId)
            }
            IconButton {
                visible: !App.selectionMine
                anchors.verticalCenter: parent.verticalCenter
                icon: "zap"
                active: App.selectionActive
                color: Theme.text
                tip: App.selectionActive ? "Remove from the Active section until there is new activity involving you"
                                         : "Keep in the Active section until it is merged, closed or dismissed"
                onClicked: App.selectionActive ? App.dismissFromActive(root.store.refId) : App.addToActive(root.store.refId)
            }
            IconButton {
                visible: root.loaded
                anchors.verticalCenter: parent.verticalCenter
                icon: root.copiedLink ? "check" : "link"
                color: Theme.text
                tip: "Copy the pull request's link"
                onClicked: {
                    Helpers.copy(root.store.details.url)
                    root.copiedLink = true
                    copied.restart()
                }
                Timer { id: copied; interval: 1500; onTriggered: root.copiedLink = false }
            }
            IconButton {
                anchors.verticalCenter: parent.verticalCenter
                icon: "refresh-cw"
                color: Theme.text
                busy: root.store.refreshing
                tip: "Reload pull request"
                onClicked: root.store.reload()
            }
            IconButton {
                visible: root.loaded
                anchors.verticalCenter: parent.verticalCenter
                icon: "external-link"
                color: Theme.text
                tip: "Open on GitHub in your browser"
                onClicked: Helpers.openUrl(root.store.details.url)
            }
            Item { width: 6; height: 1 }
            Btn {
                anchors.verticalCenter: parent.verticalCenter
                icon: root.viewerApproved ? "check" : ""
                text: root.viewerApproved
                    ? (root.store.drafts.length === 0 ? "Approved" : "Approved · " + root.store.drafts.length + " pending")
                    : (root.store.drafts.length === 0 ? "Submit review" : "Submit review (" + root.store.drafts.length + ")")
                tip: root.viewerApproved ? "You approved this pull request" : ""
                tint: root.viewerApproved ? Theme.green : Theme.accent
                primary: true
                enabled: root.loaded
                onClicked: review.visible ? review.close() : review.open()
                SubmitReview {
                    id: review
                    store: root.store
                    x: parent.width - width
                    y: parent.height + 6
                }
            }
        }
        Rectangle { anchors { left: parent.left; right: parent.right; bottom: parent.bottom } height: 1; color: Theme.border }
    }

    // Loading
    Column {
        anchors.centerIn: parent
        visible: root.store.loadState === "loading"
        spacing: 10
        Spinner { anchors.horizontalCenter: parent.horizontalCenter; size: 22 }
        Text { text: "Loading " + root.store.refId + "…"; color: Theme.secondary; font.pixelSize: 13 }
    }
    // Failed
    Column {
        anchors.centerIn: parent
        visible: root.store.loadState === "failed"
        width: Math.min(520, parent.width - 80)
        spacing: 10
        Icon { anchors.horizontalCenter: parent.horizontalCenter; name: "triangle-alert"; size: 40; color: Theme.tertiary }
        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            text: "Couldn't load pull request"
            color: Theme.text; font.pixelSize: 20; font.weight: Font.DemiBold
        }
        Text {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            text: root.store.loadError
            textFormat: Text.PlainText
            color: Theme.secondary; font.pixelSize: 13; wrapMode: Text.Wrap
        }
        Btn { anchors.horizontalCenter: parent.horizontalCenter; text: "Retry"; onClicked: root.store.reload() }
    }

    Loader {
        anchors { left: parent.left; right: parent.right; top: bar.bottom; bottom: parent.bottom }
        active: root.loaded
        sourceComponent: Item {
            PRHeader { id: header; width: parent.width; store: root.store }
            Rectangle { id: rule; anchors.top: header.bottom; width: parent.width; height: 1; color: Theme.border }
            // Both tabs stay alive, so switching doesn't lose the place in either.
            ConversationTab {
                anchors { left: parent.left; right: parent.right; top: rule.bottom; bottom: parent.bottom }
                visible: root.tab === "conversation"
                store: root.store
            }
            Loader {
                anchors { left: parent.left; right: parent.right; top: rule.bottom; bottom: parent.bottom }
                property bool wanted: root.tab === "files"
                onWantedChanged: if (wanted) active = true
                active: root.tab === "files"
                visible: root.tab === "files"
                sourceComponent: FilesTab { store: root.store }
            }
        }
    }

    // Something went wrong
    Rectangle {
        anchors { horizontalCenter: parent.horizontalCenter; bottom: parent.bottom; bottomMargin: 18 }
        visible: root.store.actionError.length > 0
        width: Math.min(640, parent.width - 60)
        height: problem.height + 24
        radius: 9
        color: Theme.card
        border.color: Theme.red
        z: 10
        Icon { id: warning; x: 12; y: 13; name: "triangle-alert"; size: 16; color: Theme.red }
        Column {
            id: problem
            anchors { left: warning.right; leftMargin: 8; right: dismiss.left; rightMargin: 8 }
            y: 12
            spacing: 2
            Text { text: "Something went wrong"; color: Theme.text; font.pixelSize: 13; font.weight: Font.DemiBold }
            Text { width: parent.width; text: root.store.actionError; textFormat: Text.PlainText; color: Theme.secondary; font.pixelSize: 12; wrapMode: Text.Wrap }
        }
        Btn {
            id: dismiss
            anchors { right: parent.right; rightMargin: 12; verticalCenter: parent.verticalCenter }
            text: "OK"
            onClicked: root.store.clearActionError()
        }
    }
}
