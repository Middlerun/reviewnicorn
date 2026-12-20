import QtQuick
import QtQuick.Controls
import Reviewnicorn.Core

// A text box for Markdown, with a tab that shows it as GitHub will render it.
Column {
    id: root
    property var store
    property alias text: field.text
    property real editorHeight: 100
    // Take the keyboard focus when the editor appears.
    property bool autoFocus: false
    property string placeholder
    property bool previewing: false
    property string html
    // Ctrl+Return in the box.
    signal submitted()

    spacing: 6

    function focusEditor() { field.forceActiveFocus() }
    onPreviewingChanged: {
        if (!previewing) return
        html = ""
        if (text.trim().length === 0) {
            html = "<p><em>Nothing to preview.</em></p>"
        } else {
            store.renderMarkdown(text, (rendered) => { root.html = rendered || "<p><em>Couldn't render the preview.</em></p>" })
        }
    }
    Component.onCompleted: if (autoFocus) field.forceActiveFocus()

    Segmented {
        options: [{ value: false, label: "Write" }, { value: true, label: "Preview" }]
        value: root.previewing
        onPicked: (value) => root.previewing = value
    }
    Item {
        width: parent.width
        height: root.editorHeight

        Flickable {
            id: scroller
            anchors.fill: parent
            visible: !root.previewing
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            TextArea.flickable: Field {
                id: field
                placeholderText: root.placeholder
                Keys.onPressed: (event) => {
                    if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter) && (event.modifiers & Qt.ControlModifier)) {
                        root.submitted()
                        event.accepted = true
                    }
                }
            }
            ScrollBar.vertical: ScrollBar {}
        }
        Rectangle {
            anchors.fill: parent
            visible: root.previewing
            color: Theme.field
            radius: 6
            border.width: 1
            border.color: Theme.border
            ScrollPane {
                anchors { fill: parent; margins: 1 }
                contentHeight: preview.height + 16
                HtmlText {
                    id: preview
                    x: 8
                    y: 8
                    width: parent.width - 16
                    html: root.html
                }
            }
            Spinner {
                anchors.centerIn: parent
                visible: root.html.length === 0
                size: 16
            }
        }
    }
}
