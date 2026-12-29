import QtQuick
import QtQuick.Controls
import Reviewnicorn.Core

// The Files changed tab: a toolbar, and the list of changed files with their diffs.
Rectangle {
    id: root
    property var store
    // The group being read, whose heading has scrolled off the top, and the expanded file whose header has.
    // Both are shown stuck to the top of the list.
    property var stuckGroup: null
    property var stickyFile: null
    color: Theme.canvas

    function delegateFor(path) {
        for (let i = 0; i < rows.count; i++) {
            const entry = rows.itemAt(i)
            if (entry && entry.item.kind === "file" && entry.item.path === path) return entry
        }
        return null
    }
    function updateSticky() {
        let group = null, file = null
        const top = list.contentY
        for (let i = 0; i < rows.count; i++) {
            const entry = rows.itemAt(i)
            if (!entry) continue
            const y = entry.y + column.y
            if (y > top + list.height) break
            if (entry.item.kind === "group" && !entry.item.collapsed && y < top) { group = entry.item; file = null }
            // What the stuck group heading covers at the top of the list.
            const inset = group ? stuckGroupHeader.height + 4 : 0
            if (entry.item.kind === "file" && entry.item.expanded && y < top + inset && y + entry.height - 12 > top + inset + 70) file = entry.item
        }
        stuckGroup = group
        stickyFile = file
    }

    function scrollToTarget() {
        const target = root.store.lineTarget
        if (!target || !target.path) return
        findTimer.path = target.path
        findTimer.lineID = target.lineID || ""
        findTimer.serial = target.serial
        findTimer.restart()
    }
    Component.onCompleted: scrollToTarget()

    Connections {
        target: root.store
        // Find: once the match's file has been opened and laid out, bring its row to the middle.
        function onFindScrollRequested(path, lineID) {
            findTimer.path = path
            findTimer.lineID = lineID
            findTimer.serial = -1
            findTimer.restart()
        }
        function onLineTargetChanged() { root.scrollToTarget() }
        function onFileCollapsed(path) { root.rememberCollapsed(path) }
        function onGroupCollapsed(number) { root.rememberGroupCollapsed(number) }
    }
    Timer {
        id: findTimer
        property string path
        property string lineID
        property int serial: -1
        interval: 80
        onTriggered: {
            const entry = root.delegateFor(path)
            if (!entry) return
            const y = entry.section && lineID.length > 0 ? entry.section.lineTop(lineID) : -1
            list.scrollTo(y < 0 ? entry.y + column.y : y - list.height / 2)
            if (serial >= 0 && root.store.lineTarget.serial === serial) root.store.clearLineTarget()
        }
    }
    // Collapsing a file or group removes everything that was on screen, which can leave the list scrolled
    // past it or its row under a stuck heading. Keep the collapsed row in view: bring it back below the
    // stuck group heading if it ended up above the view, or into the view if it ended up below it.
    property var collapseCandidate: null
    function rememberCollapse(target, top) {
        const distance = Math.abs(top - list.contentY)
        if (!root.collapseCandidate || distance < root.collapseCandidate.distance) {
            root.collapseCandidate = { group: target.group, path: target.path, distance: distance }
        }
        returnTimer.group = root.collapseCandidate.group
        returnTimer.path = root.collapseCandidate.path
        returnTimer.restart()
    }
    function rememberCollapsed(path) {
        const entry = root.delegateFor(path)
        if (!entry) return
        root.rememberCollapse({ group: -1, path: path }, entry.y + column.y)
    }
    function rememberGroupCollapsed(number) {
        for (let i = 0; i < rows.count; i++) {
            const entry = rows.itemAt(i)
            if (!entry || entry.item.kind !== "group" || entry.item.number !== number) continue
            root.rememberCollapse({ group: number, path: "" }, entry.y + column.y)
            return
        }
    }
    Timer {
        id: returnTimer
        property string path
        property int group: -1
        interval: 30
        onTriggered: {
            root.collapseCandidate = null
            for (let i = 0; i < rows.count; i++) {
                const entry = rows.itemAt(i)
                if (!entry) continue
                const match = group >= 0 ? entry.item.kind === "group" && entry.item.number === group
                                         : entry.item.kind === "file" && entry.item.path === path
                if (!match) continue
                const top = entry.y + column.y
                const bottom = top + entry.height
                const overlay = group < 0 && root.stuckGroup ? stuckGroupHeader.height + 8 : 0
                const viewTop = list.contentY + overlay
                const viewBottom = list.contentY + list.height
                if (top < viewTop) list.scrollTo(top - overlay)
                else if (bottom > viewBottom) list.scrollTo(bottom - list.height)
                break
            }
        }
    }

    FilesToolbar { id: toolbar; width: parent.width; store: root.store }
    Rectangle { id: toolbarRule; anchors.top: toolbar.bottom; width: parent.width; height: 1; color: Theme.border }
    Loader {
        id: find
        anchors.top: toolbarRule.bottom
        width: parent.width
        active: root.store.findVisible
        visible: active
        height: active ? 41 : 0
        sourceComponent: Item {
            FindBar { width: parent.width; store: root.store }
            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.border }
        }
    }

    ScrollPane {
        id: list
        anchors { left: parent.left; right: parent.right; top: find.bottom; bottom: parent.bottom }
        contentHeight: column.height + 20
        onContentYChanged: root.updateSticky()

        Column {
            id: column
            x: 16
            y: 10
            width: list.width - 32 - 8
            onHeightChanged: Qt.callLater(root.updateSticky)

            Repeater {
                id: rows
                model: root.store.rows
                Item {
                    id: entry
                    required property var item
                    required property int index
                    readonly property Item section: item.kind === "file" ? loader.item : null
                    width: column.width
                    height: loader.height
                    // Later rows are drawn over earlier ones, so each row is its own layer in list order.
                    Loader {
                        id: loader
                        width: parent.width
                        sourceComponent: entry.item.kind === "group" ? groupRow : entry.item.kind === "directory" ? directoryRow : fileRow
                    }
                    Component {
                        id: groupRow
                        GroupHeader { store: root.store; group: entry.item; isFirst: entry.index === 0 }
                    }
                    Component {
                        id: directoryRow
                        Item {
                            implicitHeight: directory.implicitHeight
                            TreeGuides { anchors.fill: parent; depth: entry.item.depth; continuing: entry.item.continuing; gapBelow: 8 }
                            DirectoryRow {
                                id: directory
                                x: entry.item.depth * 28
                                width: parent.width - x
                                store: root.store
                                item: entry.item
                            }
                        }
                    }
                    Component {
                        id: fileRow
                        FileSection {
                            store: root.store
                            item: entry.item
                            contentTop: entry.y + column.y
                            scrollY: list.contentY
                            viewHeight: list.height
                            noteLayer: notes
                        }
                    }
                }
            }
            Text {
                visible: root.store.visibleFileCount === 0
                width: parent.width
                topPadding: 40
                bottomPadding: 40
                horizontalAlignment: Text.AlignHCenter
                text: root.store.fileCount === 0 ? "This pull request has no changed files." : "No files match the filters."
                color: Theme.secondary
                font.pixelSize: 13
            }
        }
        // Sticky notes float above the whole list.
        Item { id: notes; x: column.x; y: 0; width: column.width; z: 5 }
    }

    // The headers stuck to the top
    Rectangle {
        anchors { left: list.left; top: list.top }
        visible: !!root.stuckGroup || !!root.stickyFile
        // Up to the scroll bar, not over it.
        width: list.width - (list.ScrollBar.vertical.visible ? list.ScrollBar.vertical.width : 0)
        height: stuck.height
        color: Theme.canvas
        Column {
            id: stuck
            x: 16
            width: column.width
            Loader {
                id: stuckGroupHeader
                width: parent.width
                active: !!root.stuckGroup
                visible: active
                height: active && item ? item.implicitHeight + 4 : 0
                sourceComponent: Item {
                    implicitHeight: heading.implicitHeight
                    GroupHeader { id: heading; y: 4; width: parent.width; store: root.store; group: root.stuckGroup; isFirst: true }
                    // Folding a group away from its stuck heading: go back to where the group is.
                    TapHandler {
                        grabPermissions: PointerHandler.ApprovesTakeOverByAnything
                        onTapped: {
                            returnTimer.group = root.stuckGroup.number
                            returnTimer.restart()
                        }
                    }
                }
            }
            Loader {
                // Indented like the file's own row in the tree, so the stuck header is exactly as wide as
                // the diff under it.
                x: root.stickyFile ? root.stickyFile.depth * 28 : 0
                width: parent.width - x
                active: !!root.stickyFile
                visible: active
                sourceComponent: Item {
                    implicitHeight: fileHeader.implicitHeight
                    FileHeader { id: fileHeader; width: parent.width; store: root.store; item: root.stickyFile }
                    TapHandler {
                        grabPermissions: PointerHandler.ApprovesTakeOverByAnything
                        onTapped: {
                            returnTimer.group = -1
                            returnTimer.path = root.stickyFile.path
                            returnTimer.restart()
                        }
                    }
                }
            }
        }
        Rectangle {
            anchors.top: parent.bottom
            width: parent.width
            height: 5
            gradient: Gradient {
                GradientStop { position: 0; color: Qt.rgba(0, 0, 0, 0.12) }
                GradientStop { position: 1; color: "transparent" }
            }
        }
    }

    WholeFileSheet { store: root.store }
    AskClaudeSheet { store: root.store }
}
