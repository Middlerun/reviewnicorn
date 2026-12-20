import QtQuick
import Reviewnicorn.Core

// A comment in the conversation: who and when, then what they said.
Card {
    id: root
    property var store
    property var author
    property double date: 0
    property string html
    property var meta
    readonly property bool hasBody: html.length > 0 || (!!meta && !!meta.nodeID)

    implicitHeight: content.height + 28

    Column {
        id: content
        x: 14
        y: 14
        width: parent.width - 28
        spacing: 8
        CommentHeader { author: root.author; date: root.date }
        Rectangle { visible: root.hasBody; width: parent.width; height: 1; color: Theme.border }
        CommentBody {
            visible: root.hasBody
            width: parent.width
            store: root.store
            html: root.html
            meta: root.meta
        }
    }
}
