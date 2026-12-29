import QtQuick
import QtQuick.Controls
import Reviewnicorn.Core

ApplicationWindow {
    id: window
    width: 1440
    height: 900
    minimumWidth: 1000
    minimumHeight: 640
    visible: true
    title: App.store && App.store.details.title ? App.store.details.title + " · Reviewnicorn" : "Reviewnicorn"
    color: Theme.window

    palette.window: Theme.window
    palette.windowText: Theme.text
    palette.base: Theme.field
    palette.text: Theme.text
    palette.button: Theme.panel
    palette.buttonText: Theme.text
    palette.highlight: Theme.accent
    palette.highlightedText: Theme.onAccent
    palette.placeholderText: Theme.tertiary

    Shortcut { sequences: [StandardKey.Find]; onActivated: App.beginFind() }
    Shortcut { sequences: [StandardKey.FindNext, "Ctrl+G"]; onActivated: App.findStep(1) }
    Shortcut { sequences: [StandardKey.FindPrevious, "Ctrl+Shift+G"]; onActivated: App.findStep(-1) }
    Shortcut { sequences: [StandardKey.Refresh, "F5"]; onActivated: App.refreshInbox() }
    Shortcut { sequences: [StandardKey.Preferences]; onActivated: settings.open() }
    // Cmd+O on a Mac, Ctrl+O elsewhere: opens the pull request whose URL is on the clipboard.
    Shortcut { sequences: [StandardKey.Open]; onActivated: App.openFromClipboard() }
    // Ctrl+L, or Cmd+L on a Mac: the filter and address field, as in a browser.
    Shortcut { sequence: "Ctrl+L"; onActivated: sidebar.focusFilter() }
    // The mouse's back and forward buttons do the same; the app listens for those itself.
    Shortcut { sequences: [StandardKey.Back]; onActivated: App.goBack() }
    Shortcut { sequences: [StandardKey.Forward]; onActivated: App.goForward() }

    Sidebar {
        id: sidebar
        anchors { left: parent.left; top: parent.top; bottom: parent.bottom }
        width: Math.max(240, Math.min(420, Prefs.sidebarWidth))
        onSettingsRequested: settings.open()
    }
    Rectangle {
        id: divider
        anchors { left: sidebar.right; top: parent.top; bottom: parent.bottom }
        width: 1
        color: Theme.border
        // Wider than it looks, so it is easy to catch.
        MouseArea {
            anchors { fill: parent; leftMargin: -3; rightMargin: -3 }
            cursorShape: Qt.SplitHCursor
            onPositionChanged: (mouse) => {
                if (pressed) Prefs.sidebarWidth = Math.max(240, Math.min(420, sidebar.width + mouse.x))
            }
        }
    }
    Item {
        anchors { left: divider.right; right: parent.right; top: parent.top; bottom: parent.bottom }

        // Each pull request gets a view of its own, so one PR's scroll position and tab don't carry to the next.
        Loader {
            id: detail
            anchors.fill: parent
            property string shown: App.selection
            onShownChanged: {
                active = false
                active = shown.length > 0
            }
            active: false
            sourceComponent: PRView { store: App.store }
        }
        Column {
            anchors.centerIn: parent
            visible: App.selection.length === 0
            spacing: 10
            Icon { anchors.horizontalCenter: parent.horizontalCenter; name: "git-pull-request"; size: 44; color: Theme.tertiary }
            Text {
                anchors.horizontalCenter: parent.horizontalCenter
                text: "No pull request selected"
                color: Theme.text
                font.pixelSize: 20
                font.weight: Font.DemiBold
            }
            Text {
                anchors.horizontalCenter: parent.horizontalCenter
                text: "Pick one from the sidebar, or paste a pull request URL."
                color: Theme.secondary
                font.pixelSize: 13
            }
        }
    }

    SettingsDialog { id: settings }

    // Links in descriptions and comments (HtmlText). A picture opens in the lightbox and a pull request
    // opens here; anything else goes to the browser, as everything can from the right-click menu.
    function followLink(link, image) {
        if (image) lightbox.show(image, link)
        else if (App.isPullRequestLink(link)) App.open(link)
        else Helpers.openUrl(link)
    }
    function showLinkMenu(item, link, image, x, y) {
        linkMenu.link = link
        linkMenu.image = image
        linkMenu.popup(item, x, y)
    }
    Lightbox {
        id: lightbox
        onMenuRequested: (x, y) => window.showLinkMenu(lightbox.contentItem, lightbox.link, lightbox.image, x, y)
    }
    AppMenu {
        id: linkMenu
        property string link
        property string image
        readonly property bool pullRequest: !image && App.isPullRequestLink(link)
        AppMenuItem {
            text: "Open picture"
            visible: linkMenu.image !== "" && !lightbox.opened
            height: visible ? implicitHeight : 0
            onTriggered: lightbox.show(linkMenu.image, linkMenu.link)
        }
        AppMenuItem {
            text: "Open in Reviewnicorn"
            visible: linkMenu.pullRequest
            height: visible ? implicitHeight : 0
            onTriggered: App.open(linkMenu.link)
        }
        AppMenuItem {
            text: "Open in browser"
            onTriggered: Helpers.openUrl(linkMenu.link || linkMenu.image)
        }
        AppMenuItem {
            text: "Copy link"
            onTriggered: Helpers.copy(linkMenu.link || linkMenu.image)
        }
    }
}
