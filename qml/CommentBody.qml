import QtQuick
import QtQuick.Controls
import Reviewnicorn.Core

// The body of a comment, review or description, with its reactions and, where the viewer is allowed,
// controls to edit or delete it. Editing swaps the rendered text for an editor in place.
Column {
    id: root
    property var store
    // GitHub-rendered HTML of the body.
    property string html
    // What the viewer may do with it; empty for things that can't be changed.
    property var meta
    readonly property bool hasMeta: !!meta && !!meta.nodeID
    property bool editing: false
    property bool busy: false
    property bool confirmingDelete: false

    spacing: 8
    enabled: !busy

    function run(start) {
        busy = true
        start((ok) => { root.busy = false; return ok })
    }

    Loader {
        width: parent.width
        active: root.editing
        visible: active
        sourceComponent: Column {
            spacing: 8
            MarkdownEditor {
                id: editor
                width: parent.width
                store: root.store
                editorHeight: 130
                autoFocus: true
                text: root.meta.body
            }
            Row {
                anchors.right: parent.right
                spacing: 8
                Btn { text: "Cancel"; onClicked: root.editing = false }
                Btn {
                    text: "Save"
                    primary: true
                    busy: root.busy
                    // A description may be emptied; a comment may not.
                    enabled: root.meta.kind === "description" || editor.text.trim().length > 0
                    onClicked: {
                        root.busy = true
                        root.store.edit(root.meta, editor.text, (ok) => {
                            root.busy = false
                            if (ok) root.editing = false
                        })
                    }
                }
            }
        }
    }
    HtmlText {
        visible: !root.editing && root.html.length > 0
        width: parent.width
        html: root.html
    }
    Item {
        visible: !root.editing && root.hasMeta
        width: parent.width
        height: 22

        Row {
            anchors.verticalCenter: parent.verticalCenter
            spacing: 6
            Repeater {
                model: root.hasMeta ? root.meta.reactions : []
                Rectangle {
                    id: reaction
                    required property var modelData
                    width: label.implicitWidth + 14
                    height: 20
                    radius: 10
                    color: modelData.viewerReacted ? Theme.fade(Theme.accent, 0.2) : Theme.fade(Theme.gray, 0.14)
                    border.width: modelData.viewerReacted ? 1 : 0
                    border.color: Theme.fade(Theme.accent, 0.6)
                    Text {
                        id: label
                        anchors.centerIn: parent
                        text: reaction.modelData.emoji + " " + reaction.modelData.count
                        color: Theme.text
                        font.pixelSize: 11
                    }
                    TapHandler { onTapped: root.store.toggleReaction(reaction.modelData.content, root.meta) }
                    Tip { text: reaction.modelData.viewerReacted ? "Remove your reaction" : "Add your reaction" }
                }
            }
            IconButton {
                icon: "smile"
                tip: "Add a reaction"
                padding: 3
                onClicked: picker.open()
                Popup {
                    id: picker
                    y: parent.height + 2
                    padding: 4
                    background: Rectangle { color: Theme.card; border.color: Theme.border; radius: 8 }
                    contentItem: Row {
                        Repeater {
                            model: Helpers.reactionChoices()
                            IconButton {
                                required property var modelData
                                text: modelData.emoji
                                fontSize: 16
                                color: Theme.text
                                onClicked: {
                                    picker.close()
                                    root.store.toggleReaction(modelData.content, root.meta)
                                }
                            }
                        }
                    }
                }
            }
        }
        Row {
            anchors { right: parent.right; verticalCenter: parent.verticalCenter }
            spacing: 2
            Text {
                visible: root.confirmingDelete
                anchors.verticalCenter: parent.verticalCenter
                text: "Delete this comment? This can't be undone."
                color: Theme.secondary
                font.pixelSize: 11
            }
            IconButton {
                visible: root.confirmingDelete
                text: "Delete"
                color: Theme.red
                onClicked: {
                    root.confirmingDelete = false
                    root.busy = true
                    root.store.remove(root.meta, (ok) => { root.busy = false })
                }
            }
            IconButton {
                visible: root.confirmingDelete
                text: "Keep"
                color: Theme.accent
                onClicked: root.confirmingDelete = false
            }
            IconButton {
                id: more
                visible: root.hasMeta && (!!root.meta.canEdit || !!root.meta.canDelete) && !root.confirmingDelete
                icon: "ellipsis"
                tip: "More actions"
                onClicked: actions.toggle(more, 0, more.height + 2)
                AppMenu {
                    id: actions
                    AppMenuItem {
                        text: "Edit"
                        visible: root.hasMeta && !!root.meta.canEdit
                        height: visible ? implicitHeight : 0
                        onTriggered: root.editing = true
                    }
                    AppMenuItem {
                        text: "Delete"
                        destructive: true
                        visible: root.hasMeta && !!root.meta.canDelete
                        height: visible ? implicitHeight : 0
                        onTriggered: root.confirmingDelete = true
                    }
                }
            }
        }
    }
}
