import QtQuick
import Reviewnicorn.Core

// One vertical guide per ancestor folder, down the left of a row of the file tree. Rows touch, so the
// guides join into continuous lines running down from each folder. A guide whose folder ends with this
// row stops short of the row's bottom gap, so it doesn't run into the next row.
Item {
    id: root
    property int depth: 0
    // How many of the enclosing folders also contain the next row.
    property int continuing: 0
    property real gapBelow: 0
    readonly property real indent: 28

    Repeater {
        model: root.depth
        Rectangle {
            required property int index
            x: index * root.indent + 7
            width: 1
            height: root.height - (index < root.continuing ? 0 : root.gapBelow)
            color: Theme.border
        }
    }
}
