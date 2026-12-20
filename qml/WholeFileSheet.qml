import QtQuick
import QtQuick.Controls
import Reviewnicorn.Core

// A sheet showing one file from top to bottom, with the PR's changes marked in it.
Popup {
    id: root
    property var store
    readonly property string path: store.wholeFile
    readonly property var file: {
        const rows = store.rows
        for (let i = 0; i < rows.count; i++) {
            const row = rows.get(i)
            if (row.kind === "file" && row.path === path) return row
        }
        return null
    }

    parent: Overlay.overlay
    anchors.centerIn: parent
    // Nearly all of the window behind it.
    width: Math.max(600, parent.width - 80)
    height: Math.max(400, parent.height - 90)
    modal: true
    padding: 0
    visible: path.length > 0
    // Takes the keyboard, or Escape would never reach it.
    focus: true
    closePolicy: Popup.CloseOnEscape
    onClosed: if (store.wholeFile.length > 0) store.closeWholeFile()
    background: Rectangle { color: Theme.window; border.color: Theme.border; radius: 10 }
    Overlay.modal: Rectangle { color: Qt.rgba(0, 0, 0, 0.35) }

    contentItem: Item {
        Item {
            id: bar
            width: parent.width
            height: 50
            Row {
                x: 12
                anchors.verticalCenter: parent.verticalCenter
                spacing: 10
                TextEdit {
                    readOnly: true
                    selectByMouse: true
                    text: root.path
                    color: Theme.text
                    selectionColor: Theme.textSelection
                    selectedTextColor: Theme.text
                    font.family: Theme.monoFamily
                    font.pixelSize: 13
                    font.weight: Font.Medium
                }
                Text { anchors.verticalCenter: parent.verticalCenter; visible: !!root.file; text: root.file ? "+" + root.file.additions : ""; color: Theme.green; font.pixelSize: 11 }
                Text { anchors.verticalCenter: parent.verticalCenter; visible: !!root.file; text: root.file ? "−" + root.file.deletions : ""; color: Theme.red; font.pixelSize: 11 }
            }
            Row {
                anchors { right: parent.right; rightMargin: 12; verticalCenter: parent.verticalCenter }
                spacing: 10
                Segmented {
                    options: [{ value: false, label: "Unified" }, { value: true, label: "Split" }]
                    value: Prefs.splitDiff
                    onPicked: (value) => Prefs.splitDiff = value
                }
                Btn { text: "Done"; onClicked: root.close() }
            }
            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.border }
        }
        Rectangle {
            anchors { fill: parent; topMargin: bar.height; margins: 1 }
            color: Theme.card
            ScrollPane {
                id: scroller
                anchors.fill: parent
                contentHeight: body.item ? body.item.implicitHeight : 0
                Loader {
                    id: body
                    width: scroller.width - 10
                    active: root.path.length > 0
                    sourceComponent: DiffBody {
                        store: root.store
                        path: root.path
                        whole: true
                        viewTop: scroller.contentY
                        viewHeight: scroller.height
                    }
                }
            }
        }
    }
}
