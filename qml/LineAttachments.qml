import QtQuick
import Reviewnicorn.Core

// Threads, pending drafts and the composer anchored to one diff line.
Rectangle {
    id: root
    property var store
    // The line, as an encoded key.
    property string key
    property real inset: 60
    // Looked up again whenever threads or drafts change.
    readonly property var threads: { store.threadsRevision; return store.threadsAt(key) }
    readonly property var drafts: { store.drafts; return store.draftsAt(key) }
    readonly property bool composing: store.composing === key
    readonly property real contentHeight: content.height + 16

    color: Theme.attachment

    Column {
        id: content
        x: root.inset
        y: 8
        width: Math.min(760, root.width - root.inset - 12)
        spacing: 8
        Repeater {
            model: root.threads
            ThreadView {
                required property var modelData
                width: content.width
                store: root.store
                thread: modelData
            }
        }
        Repeater {
            model: root.drafts
            DraftCard {
                required property var modelData
                width: content.width
                store: root.store
                draft: modelData
            }
        }
        Loader {
            width: content.width
            active: root.composing
            visible: active
            sourceComponent: Composer { store: root.store }
        }
    }
}
