import QtQuick
import QtQuick.Controls
import Reviewnicorn.Core

// The box at the end of the conversation that says whether the PR can be merged, and merges it.
Card {
    id: root
    property var store
    readonly property var details: store.details
    readonly property var info: store.mergeInfo
    readonly property bool hasInfo: !!info.status
    property string chosenMethod
    // "", "merge" or "autoMerge"
    property string confirming
    property bool bypass: false
    property bool showingChecks: false
    property bool busy: false

    readonly property var labels: ({ MERGE: "Create a merge commit", SQUASH: "Squash and merge", REBASE: "Rebase and merge" })
    readonly property var verbs: ({ MERGE: "merge", SQUASH: "squash and merge", REBASE: "rebase and merge" })
    readonly property string method: hasInfo && info.allowedMethods.indexOf(chosenMethod) >= 0 ? chosenMethod : (info.defaultMethod || "MERGE")
    // Merge now when GitHub will take it, or when the viewer chooses to bypass the requirements.
    readonly property bool direct: hasInfo && (info.isReady || (bypass && info.canBypass))
    readonly property bool canAuto: hasInfo && !direct && !info.autoMerge && info.canEnableAutoMerge

    // The open pull requests below this one in its stack. GitHub merges them along with it.
    readonly property var below: details.stack.entries
        ? details.stack.entries.filter((entry) => entry.position < details.stack.position && entry.state === "OPEN") : []
    readonly property string stackWord: below.length > 0 ? " stack" : ""

    function count(list, test) { return list.filter(test).length }
    function counted(n, noun) { return n === 1 ? "1 " + noun : n + " " + noun + "s" }

    readonly property var review: {
        const approvals = count(details.reviewers, (r) => r.state === "approved")
        const objections = count(details.reviewers, (r) => r.state === "changesRequested")
        const approved = ["circle-check", Theme.green, "Changes approved", counted(approvals, "approving review") + "."]
        const objected = ["circle-alert", Theme.red, "Changes requested", counted(objections, "review") + " requesting changes."]
        switch (details.reviewDecision) {
        case "APPROVED": return approved
        case "CHANGES_REQUESTED": return objected
        case "REVIEW_REQUIRED": {
            const owners = details.reviewers.some((r) => r.state === "pending" && r.asCodeOwner)
            return ["user-check", Theme.orange, "Review required",
                    owners ? "Waiting on an approving review from code owners."
                    : approvals > 0 ? counted(approvals, "approving review") + " so far; more are needed."
                    : "An approving review is needed before merging."]
        }
        }
        // GitHub gives no decision when the requirements come from rulesets, so use the app's own reading.
        if (objections > 0) return objected
        if (approvals === 0 || store.approval.length === 0) return null
        return store.approval === "full" ? approved
            : ["user-check", Theme.orange, "Review required",
               counted(approvals, "approving review") + " so far; more approval is needed, such as from code owners."]
    }
    // Headline and breakdown of the PR's checks.
    readonly property var checksSummary: {
        const checks = details.checks
        const failing = count(checks, (c) => c.state === "failure"), pending = count(checks, (c) => c.state === "pending")
        const passed = count(checks, (c) => c.state === "success"), other = checks.length - failing - pending - passed
        const detail = [failing > 0 ? failing + " failing" : "", pending > 0 ? pending + " in progress" : "",
                        passed > 0 ? passed + " successful" : "", other > 0 ? other + " skipped or neutral" : ""]
            .filter((part) => part.length > 0).join(", ") + "."
        if (failing > 0) return ["circle-x", Theme.red, "Some checks were not successful", detail]
        if (pending > 0) return ["clock", Theme.orange, "Some checks haven't completed yet", detail]
        return ["circle-check", Theme.green, "All checks have passed", detail]
    }

    function run(start) {
        busy = true
        start((ok) => { root.busy = false })
    }
    function begin(kind) {
        const message = info.messages[method] || {}
        headline.text = message.headline || ""
        body.text = message.body || ""
        confirming = kind
    }

    implicitHeight: rows.height
    clip: true
    enabled: !busy

    component Divider: Rectangle { width: rows.width; height: 1; color: Theme.border }

    Column {
        id: rows
        width: parent.width

        MergeRow {
            visible: root.details.state === "MERGED"
            width: parent.width
            symbol: "git-merge"; tint: Theme.purple; title: "Pull request merged"
            detail: root.details.headRefName + " was merged into " + root.details.baseRefName + "."
        }
        MergeRow {
            visible: root.details.state === "CLOSED"
            width: parent.width
            symbol: "circle-x"; tint: Theme.red; title: "Closed with unmerged commits"
            detail: "This pull request was closed without being merged."
        }
        Column {
            visible: root.details.state === "OPEN"
            width: parent.width

            MergeRow {
                visible: !!root.review
                width: parent.width
                symbol: root.review ? root.review[0] : ""; tint: root.review ? root.review[1] : Theme.secondary
                title: root.review ? root.review[2] : ""; detail: root.review ? root.review[3] : ""
            }
            Divider { visible: !!root.review }

            MergeRow {
                visible: root.details.checks.length > 0
                width: parent.width
                symbol: root.checksSummary[0]; tint: root.checksSummary[1]; title: root.checksSummary[2]; detail: root.checksSummary[3]
                IconButton {
                    text: root.showingChecks ? "Hide checks" : "Show checks"
                    color: Theme.accent
                    onClicked: root.showingChecks = !root.showingChecks
                }
            }
            Column {
                visible: root.showingChecks && root.details.checks.length > 0
                x: 46
                width: parent.width - 60
                spacing: 7
                bottomPadding: 12
                Repeater {
                    model: root.showingChecks ? root.details.checks : []
                    CheckItem { required property var modelData; width: parent.width; check: modelData; showsRequired: true }
                }
            }
            Divider { visible: root.details.checks.length > 0 }

            MergeRow {
                visible: !root.hasInfo
                width: parent.width
                symbol: "circle-dashed"; title: "Checking merge status…"
            }
            Column {
                visible: root.hasInfo
                width: parent.width

                // The branch
                MergeRow {
                    visible: root.info.mergeable === "conflicting"
                    width: parent.width
                    symbol: "triangle-alert"; tint: Theme.red; title: "This branch has conflicts that must be resolved"
                    detail: "Resolve them on the branch and push, then merging can go ahead."
                }
                MergeRow {
                    visible: root.info.mergeable !== "conflicting" && root.info.status === "BEHIND"
                    width: parent.width
                    symbol: "triangle-alert"; tint: Theme.orange; title: "This branch is out of date with the base branch"
                    detail: "Merge the latest changes from " + root.details.baseRefName + " into this branch."
                    Btn { visible: !!root.info.canUpdateBranch; text: "Update branch"; onClicked: root.run((done) => root.store.updateBranch(done)) }
                }
                MergeRow {
                    visible: root.info.mergeable === "unknown" && root.info.status !== "BEHIND"
                    width: parent.width
                    symbol: "circle-dashed"; title: "Checking for conflicts…"
                }
                MergeRow {
                    visible: root.info.mergeable === "mergeable" && root.info.status !== "BEHIND"
                    width: parent.width
                    symbol: "circle-check"; tint: Theme.green; title: "No conflicts with the base branch"
                    detail: "Merging can be performed automatically."
                    // Offered even when it isn't required, as on GitHub.
                    Btn {
                        visible: !!root.info.canUpdateBranch
                        text: "Update branch"
                        tip: "Merge the latest changes from " + root.details.baseRefName + " into this branch"
                        onClicked: root.run((done) => root.store.updateBranch(done))
                    }
                }

                // A draft can't be merged
                Divider { visible: root.details.isDraft }
                MergeRow {
                    visible: root.details.isDraft
                    width: parent.width
                    symbol: "pencil"; title: "This pull request is still a draft"; detail: "Draft pull requests can't be merged."
                    Btn { visible: !!root.info.canMarkReady; text: "Ready for review"; onClicked: root.run((done) => root.store.markReady(done)) }
                }

                Column {
                    visible: !root.details.isDraft
                    width: parent.width

                    Divider { visible: root.info.status === "BLOCKED" }
                    MergeRow {
                        visible: root.info.status === "BLOCKED"
                        width: parent.width
                        symbol: "octagon-x"; tint: Theme.red; title: "Merging is blocked"
                        detail: "The requirements for merging into " + root.details.baseRefName + " haven't been met."
                    }
                    Divider { visible: !!root.info.queueEntry || !!root.info.autoMerge }
                    MergeRow {
                        visible: !!root.info.queueEntry
                        width: parent.width
                        symbol: "clock"; tint: Theme.orange; title: "Queued to merge"
                        detail: root.info.queueEntry ? "Position " + root.info.queueEntry.position + " in the merge queue for " + root.details.baseRefName + "." : ""
                        Btn { text: "Remove from queue"; onClicked: root.run((done) => root.store.dequeue(done)) }
                    }
                    MergeRow {
                        visible: !root.info.queueEntry && !!root.info.autoMerge
                        width: parent.width
                        symbol: "clock"; tint: Theme.orange; title: "Auto-merge enabled"
                        detail: root.info.autoMerge ? "Will " + root.verbs[root.info.autoMerge.method] + " once the requirements are met"
                            + (root.info.autoMerge.enabledBy ? ". Enabled by " + root.info.autoMerge.enabledBy + "." : ".") : ""
                        Btn { visible: !!root.info.canDisableAutoMerge; text: "Disable auto-merge"; onClicked: root.run((done) => root.store.disableAutoMerge(done)) }
                    }

                    // Merging
                    Divider { visible: !root.info.queueEntry }
                    Column {
                        visible: !root.info.queueEntry
                        x: 14
                        width: parent.width - 28
                        topPadding: 14
                        bottomPadding: 14
                        spacing: 10

                        Text {
                            visible: !!root.info.canMerge && root.below.length > 0
                            width: parent.width
                            wrapMode: Text.Wrap
                            text: "Merging this also merges the " + (root.below.length === 1 ? "pull request" : root.below.length + " pull requests")
                                  + " below it in the stack: " + root.below.map((entry) => "#" + entry.number).join(", ") + "."
                            color: Theme.secondary
                            font.pixelSize: 12
                        }
                        Text {
                            visible: !root.info.canMerge
                            text: "You don't have permission to merge this pull request."
                            color: Theme.secondary
                            font.pixelSize: 12
                        }
                        Row {
                            visible: !!root.info.canMerge && !!root.info.usesMergeQueue && root.confirming.length === 0
                            spacing: 10
                            Btn {
                                text: "Merge" + root.stackWord + " when ready"
                                primary: true
                                tint: Theme.green
                                enabled: root.info.mergeable !== "conflicting"
                                onClicked: {
                                    if (root.info.isReady) {
                                        root.run((done) => {
                                            root.store.enqueue((ok) => {
                                                if (ok) App.refreshInbox()
                                                done(ok)
                                            })
                                        })
                                    } else {
                                        root.begin("autoMerge")
                                    }
                                }
                            }
                            Text {
                                anchors.verticalCenter: parent.verticalCenter
                                text: "Adds this pull request to the merge queue for " + root.details.baseRefName + "."
                                textFormat: Text.PlainText
                                color: Theme.secondary
                                font.pixelSize: 12
                            }
                        }

                        // Choosing to merge
                        Row {
                            visible: !!root.info.canMerge && !root.info.usesMergeQueue && root.confirming.length === 0
                            spacing: 6
                            Btn {
                                visible: root.direct || root.canAuto || !root.info.autoMerge
                                text: root.direct || !root.canAuto ? root.labels[root.method] + root.stackWord
                                    : "Enable auto-merge" + (root.below.length > 0 ? " for stack" : "") + " (" + root.verbs[root.method] + ")"
                                primary: true
                                tint: root.direct ? (root.info.isReady ? Theme.green : Theme.red) : Theme.accent
                                enabled: root.direct || root.canAuto
                                busy: root.busy
                                onClicked: root.begin(root.direct ? "merge" : "autoMerge")
                            }
                            // The repository's other merge methods.
                            IconButton {
                                visible: root.hasInfo && root.info.allowedMethods.length > 1 && (root.direct || root.canAuto)
                                anchors.verticalCenter: parent.verticalCenter
                                icon: "chevron-down"
                                tip: "Choose how to merge"
                                onClicked: methods.toggle()
                                AppMenu {
                                    id: methods
                                    Repeater {
                                        model: root.hasInfo ? root.info.allowedMethods : []
                                        AppMenuItem {
                                            required property string modelData
                                            text: root.labels[modelData]
                                            checkable: true
                                            checked: root.method === modelData
                                            onTriggered: root.chosenMethod = modelData
                                        }
                                    }
                                }
                            }
                        }
                        TickBox {
                            visible: !!root.info.canMerge && !root.info.usesMergeQueue && root.confirming.length === 0
                                     && !root.info.isReady && !!root.info.canBypass
                            text: "Merge without waiting for requirements to be met (bypass rules)"
                            checked: root.bypass
                            onToggled: root.bypass = !root.bypass
                        }

                        // Confirming it
                        Column {
                            visible: !!root.info.canMerge && root.confirming.length > 0
                            width: parent.width
                            spacing: 10
                            Text {
                                visible: root.method !== "REBASE"
                                text: "Commit message"
                                color: Theme.text
                                font.pixelSize: 12
                                font.weight: Font.DemiBold
                            }
                            Field {
                                id: headline
                                visible: root.method !== "REBASE"
                                width: parent.width
                                placeholderText: "Title (leave empty for GitHub's default)"
                            }
                            Flickable {
                                visible: root.method !== "REBASE"
                                width: parent.width
                                height: 90
                                clip: true
                                TextArea.flickable: Field { id: body }
                                ScrollBar.vertical: ScrollBar {}
                            }
                            Text {
                                visible: root.method === "REBASE"
                                text: "The commits on this branch will be rebased onto " + root.details.baseRefName + "."
                                textFormat: Text.PlainText
                                color: Theme.secondary
                                font.pixelSize: 12
                            }
                            Row {
                                spacing: 10
                                Btn {
                                    readonly property bool auto: root.confirming === "autoMerge"
                                    text: auto ? "Confirm auto-merge" : "Confirm " + root.verbs[root.method] + root.stackWord
                                    primary: true
                                    tint: auto ? Theme.accent : root.info.isReady ? Theme.green : Theme.red
                                    busy: root.busy
                                    onClicked: {
                                        const auto = root.confirming === "autoMerge"
                                        root.busy = true
                                        root.store.merge(root.method, headline.text, body.text, auto, (ok) => {
                                            root.busy = false
                                            if (!ok) return
                                            root.confirming = ""
                                            root.bypass = false
                                            App.refreshInbox()
                                        })
                                    }
                                }
                                Btn { text: "Cancel"; onClicked: root.confirming = "" }
                            }
                        }
                    }
                }
            }
        }
    }
}
