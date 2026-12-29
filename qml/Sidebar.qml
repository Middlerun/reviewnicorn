import QtQuick
import QtQuick.Controls
import Reviewnicorn.Core

// The inbox: a field to filter it or open a PR by URL, then the pull requests in sections.
Rectangle {
    id: root
    color: Theme.panel
    signal settingsRequested()
    function focusFilter() {
        input.forceActiveFocus()
        input.selectAll()
    }

    Column {
        id: top
        anchors { left: parent.left; right: parent.right; top: parent.top }
        topPadding: 8
        spacing: 0

        Item {
            width: parent.width
            height: 30
            Rectangle {
                anchors { left: parent.left; right: buttons.left; leftMargin: 10; rightMargin: 4; verticalCenter: parent.verticalCenter }
                height: 28
                radius: 7
                color: Theme.fade(Theme.gray, 0.16)
                Icon { id: glass; x: 8; anchors.verticalCenter: parent.verticalCenter; name: "search"; size: 13; color: Theme.secondary }
                TextInput {
                    id: input
                    anchors { left: glass.right; right: clear.left; leftMargin: 6; rightMargin: 4; verticalCenter: parent.verticalCenter }
                    color: Theme.text
                    selectionColor: Theme.textSelection
                    selectedTextColor: Theme.text
                    font.pixelSize: 13
                    clip: true
                    selectByMouse: true
                    text: App.filter
                    onTextEdited: App.filter = text
                    onAccepted: App.openInput()
                    Text {
                        visible: input.text.length === 0
                        text: "Filter, or paste a PR URL"
                        color: Theme.tertiary
                        font.pixelSize: 13
                    }
                }
                IconButton {
                    id: clear
                    anchors { right: parent.right; rightMargin: 2; verticalCenter: parent.verticalCenter }
                    visible: input.text.length > 0
                    icon: "circle-x"
                    color: Theme.tertiary
                    tip: "Clear"
                    onClicked: App.filter = ""
                }
            }
            Row {
                id: buttons
                anchors { right: parent.right; rightMargin: 6; verticalCenter: parent.verticalCenter }
                IconButton {
                    icon: "refresh-cw"
                    busy: App.isLoadingInbox
                    tip: "Refresh inbox"
                    onClicked: App.refreshInbox()
                }
                IconButton {
                    icon: "settings"
                    tip: "Settings"
                    onClicked: root.settingsRequested()
                }
            }
        }
        Item { width: 1; height: 8 }
        IconButton {
            x: 10
            visible: App.typedRef.length > 0
            icon: "circle-arrow-right"
            text: "Open " + App.typedRef
            color: Theme.accent
            fontSize: 13
            onClicked: App.openInput()
        }
    }

    ScrollPane {
        anchors { left: parent.left; right: parent.right; top: top.bottom; bottom: parent.bottom }
        contentHeight: list.height + 12

        Column {
            id: list
            x: 10
            width: parent.width - 20
            spacing: 2

            Row {
                visible: App.inboxError.length > 0
                x: 6
                width: parent.width - 12
                spacing: 5
                Icon { name: "triangle-alert"; size: 12; color: Theme.red }
                Text {
                    width: parent.width - 20
                    text: App.inboxError
                    textFormat: Text.PlainText
                    color: Theme.red
                    font.pixelSize: 11
                    wrapMode: Text.Wrap
                }
            }
            Text {
                visible: App.lookupStatus.length > 0
                x: 6
                text: App.lookupStatus
                textFormat: Text.PlainText
                color: Theme.secondary
                font.pixelSize: 11
            }
            Repeater {
                model: App.sections
                Column {
                    id: section
                    required property var modelData
                    width: list.width
                    spacing: 2

                    // A section title, set larger and darker than the rows, with space above it.
                    Item {
                        width: parent.width
                        height: 42
                        Row {
                            x: 6
                            anchors { bottom: parent.bottom; bottomMargin: 4 }
                            spacing: 6
                            Text {
                                text: section.modelData.title
                                textFormat: Text.PlainText
                                color: Theme.text
                                font.pixelSize: 13
                                font.weight: Font.Bold
                            }
                            Text {
                                visible: section.modelData.rows.length > 0
                                anchors.baseline: parent.children[0].baseline
                                text: section.modelData.rows.length
                                color: Theme.secondary
                                font.pixelSize: 11
                                font.weight: Font.Medium
                            }
                        }
                    }
                    Text {
                        visible: section.modelData.placeholder.length > 0
                        x: 6
                        height: 18
                        text: section.modelData.placeholder
                        color: Theme.secondary
                        font.pixelSize: 11
                    }
                    Repeater {
                        model: section.modelData.rows
                        PRRow {
                            required property var modelData
                            width: section.width
                            row: modelData
                        }
                    }
                }
            }
        }
    }
}
