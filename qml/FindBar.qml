import QtQuick
import Reviewnicorn.Core

// The find-in-diff field, shown under the toolbar while searching.
Item {
    id: root
    property var store
    readonly property string status: store.findQuery.length === 0 ? "Searches the lines shown in the diff"
        : store.findCount === 0 ? "No matching lines" : "Line " + (store.findIndex + 1) + " of " + store.findCount

    implicitHeight: 40

    function focusField() {
        field.forceActiveFocus()
        field.selectAll()
    }
    Component.onCompleted: focusField()
    Connections {
        target: root.store
        function onFindFocusRequested() { root.focusField() }
    }

    Row {
        x: 12
        anchors.verticalCenter: parent.verticalCenter
        spacing: 8
        Icon { anchors.verticalCenter: parent.verticalCenter; name: "search"; size: 13; color: Theme.secondary }
        Rectangle {
            width: 280
            height: 26
            radius: 6
            color: Theme.field
            border.width: 1
            border.color: field.activeFocus ? Theme.accent : Theme.border
            TextInput {
                id: field
                anchors { fill: parent; leftMargin: 8; rightMargin: 8 }
                verticalAlignment: TextInput.AlignVCenter
                color: Theme.text
                selectionColor: Theme.textSelection
                selectedTextColor: Theme.text
                font.pixelSize: 13
                clip: true
                selectByMouse: true
                text: root.store.findQuery
                onTextEdited: root.store.findQuery = text
                // Return goes to the next match, Shift-Return to the previous one.
                Keys.onReturnPressed: (event) => root.store.findStep(event.modifiers & Qt.ShiftModifier ? -1 : 1)
                Keys.onEnterPressed: (event) => root.store.findStep(event.modifiers & Qt.ShiftModifier ? -1 : 1)
                Keys.onEscapePressed: root.store.closeFind()
                Text { visible: field.text.length === 0; anchors.verticalCenter: parent.verticalCenter; text: "Find in diff"; color: Theme.tertiary; font.pixelSize: 13 }
            }
        }
        Text { anchors.verticalCenter: parent.verticalCenter; text: root.status; textFormat: Text.PlainText; color: Theme.secondary; font.pixelSize: 12 }
        IconButton { anchors.verticalCenter: parent.verticalCenter; icon: "chevron-up"; tip: "Previous match"; enabled: root.store.findCount > 0; onClicked: root.store.findStep(-1) }
        IconButton { anchors.verticalCenter: parent.verticalCenter; icon: "chevron-down"; tip: "Next match"; enabled: root.store.findCount > 0; onClicked: root.store.findStep(1) }
    }
    Btn {
        anchors { right: parent.right; rightMargin: 12; verticalCenter: parent.verticalCenter }
        text: "Done"
        onClicked: root.store.closeFind()
    }
}
