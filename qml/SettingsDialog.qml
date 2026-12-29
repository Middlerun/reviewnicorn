import QtQuick
import QtQuick.Controls
import Reviewnicorn.Core

Popup {
    id: root
    modal: true
    anchors.centerIn: Overlay.overlay
    width: 520
    padding: 18
    background: Rectangle {
        color: Theme.window
        border.color: Theme.border
        radius: 10
    }
    Overlay.modal: Rectangle { color: "#55000000" }

    readonly property var models: [
        { value: "sonnet", label: "Sonnet" },
        { value: "opus", label: "Opus" },
        { value: "fable", label: "Fable" },
        { value: "haiku", label: "Haiku" },
        { value: "", label: "Claude Code default" },
    ]

    contentItem: Column {
        spacing: 12
        Text { text: "Settings"; color: Theme.text; font.pixelSize: 15; font.weight: Font.DemiBold }
        Row {
            spacing: 10
            Text { anchors.verticalCenter: parent.verticalCenter; text: "Appearance"; color: Theme.text; font.pixelSize: 13 }
            Segmented {
                options: [{ value: "light", label: "Light" }, { value: "dark", label: "Dark" }, { value: "system", label: "System" }]
                value: Prefs.appearance
                onPicked: (value) => Prefs.appearance = value
            }
        }
        Row {
            spacing: 10
            Text { anchors.verticalCenter: parent.verticalCenter; text: "Claude model"; color: Theme.text; font.pixelSize: 13 }
            Segmented {
                options: root.models
                value: Prefs.claudeModel
                onPicked: (value) => Prefs.claudeModel = value
            }
        }
        Text {
            width: parent.width
            text: "Used to summarise and categorise files via the Claude Code CLI."
            color: Theme.secondary
            font.pixelSize: 11
            wrapMode: Text.Wrap
        }
        Row {
            spacing: 10
            Text { anchors.verticalCenter: parent.verticalCenter; text: "Notifications"; color: Theme.text; font.pixelSize: 13 }
            TickBox {
                anchors.verticalCenter: parent.verticalCenter
                text: "Notify when a pull request is merged"
                tip: "Your pull requests and those in Active, unless you merged them yourself"
                checked: Prefs.notifyQueuedMerge
                onToggled: Prefs.notifyQueuedMerge = !Prefs.notifyQueuedMerge
            }
        }
        Row {
            spacing: 10
            Text { anchors.verticalCenter: parent.verticalCenter; text: "Clones and cache"; color: Theme.text; font.pixelSize: 13 }
            Btn { text: "Show in file manager"; onClicked: App.showDataFolder() }
        }
        Btn {
            anchors.right: parent.right
            text: "Done"
            primary: true
            onClicked: root.close()
        }
    }
}
