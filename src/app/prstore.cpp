#include "prstore.h"

#include "analysis.h"
#include "asksession.h"
#include "claude.h"
#include "github.h"
#include "prefs.h"
#include "repomanager.h"

#include <QClipboard>
#include <QCollator>
#include <QGuiApplication>
#include <QPointer>
#include <QRegularExpression>
#include <QUuid>

#include <functional>
#include <map>
#include <memory>

namespace {

/// Separates a tree's scope from a folder's path in the key that identifies the folder.
const QChar scopeSeparator(0x1);

void finish(QJSValue done, bool ok) {
    if (done.isCallable()) done.call({QJSValue(ok)});
}

// MARK: Showing a change before GitHub confirms it
//
// Resolving, commenting, editing, deleting and reacting are drawn at once, by changing the loaded pull
// request the way GitHub is about to. The request then goes out; when it succeeds the pull request is
// loaded again and the real thing replaces the guess, and when it fails the guess is taken back.

/// Applies `change` to every map in a tree of lists and maps, innermost first. A map it returns false
/// for is dropped from the list that holds it.
QVariant patched(const QVariant &value, const std::function<bool(QVariantMap &)> &change, bool *keep = nullptr) {
    if (value.typeId() == QMetaType::QVariantList) {
        QVariantList out;
        for (const QVariant &item : value.toList()) {
            bool wanted = true;
            const QVariant result = patched(item, change, &wanted);
            if (wanted) out.append(result);
        }
        return out;
    }
    if (value.typeId() == QMetaType::QVariantMap) {
        QVariantMap map = value.toMap();
        for (auto it = map.begin(); it != map.end(); ++it) it.value() = patched(it.value(), change);
        const bool wanted = change(map);
        if (keep) *keep = wanted;
        return map;
    }
    return value;
}

bool isThreadMap(const QVariantMap &map) { return map.contains("isResolved") && map.contains("comments"); }
bool hasNode(const QVariantMap &map, const QString &nodeID) { return map.value("meta").toMap().value("nodeID") == nodeID; }

/// Markdown as rough HTML, to show what was just written until GitHub's own rendering arrives.
QString roughHtml(const QString &markdown) {
    static const QRegularExpression blank(QStringLiteral("\\n\\s*\\n")), code(QStringLiteral("`([^`\\n]+)`"));
    QStringList paragraphs;
    for (QString paragraph : markdown.trimmed().toHtmlEscaped().split(blank, Qt::SkipEmptyParts)) {
        paragraph.replace(code, QStringLiteral("<code>\\1</code>"));
        paragraphs.append(QStringLiteral("<p>") + paragraph.replace(u'\n', QStringLiteral("<br>")) + QStringLiteral("</p>"));
    }
    return paragraphs.join(QString());
}

QString pendingID() {
    static int next = 0;
    return QStringLiteral("pending-%1").arg(++next);
}

QVariantMap commentMap(const ThreadComment &comment) {
    return {{"id", comment.id}, {"author", comment.author.toVariant()}, {"bodyHTML", comment.bodyHTML},
            {"date", comment.date.toMSecsSinceEpoch()}, {"meta", comment.meta}};
}

void applyResolved(PRDetails &details, const QString &threadID, bool resolved) {
    for (ReviewThread &thread : details.threads) {
        if (thread.id == threadID) thread.isResolved = resolved;
    }
    details.timeline = patched(details.timeline, [&](QVariantMap &map) {
        if (isThreadMap(map) && map.value("id") == threadID) map["isResolved"] = resolved;
        return true;
    }).toList();
}

/// Changes what the viewer may do with a comment, review or description, wherever it is held.
void applyMeta(PRDetails &details, const QString &nodeID, const std::function<void(QVariantMap &)> &change) {
    for (ReviewThread &thread : details.threads) {
        for (ThreadComment &comment : thread.comments) {
            if (comment.meta.value("nodeID") == nodeID) change(comment.meta);
        }
    }
    if (details.descriptionMeta.value("nodeID") == nodeID) change(details.descriptionMeta);
    details.timeline = patched(details.timeline, [&](QVariantMap &map) {
        if (hasNode(map, nodeID)) {
            QVariantMap meta = map.value("meta").toMap();
            change(meta);
            map["meta"] = meta;
        }
        return true;
    }).toList();
}

void applyBody(PRDetails &details, const QString &nodeID, const QString &body) {
    const QString html = roughHtml(body);
    applyMeta(details, nodeID, [&](QVariantMap &meta) { meta["body"] = body; });
    for (ReviewThread &thread : details.threads) {
        for (ThreadComment &comment : thread.comments) {
            if (comment.meta.value("nodeID") == nodeID) comment.bodyHTML = html;
        }
    }
    if (details.descriptionMeta.value("nodeID") == nodeID) {
        details.body = body;
        details.bodyHTML = html;
    }
    details.timeline = patched(details.timeline, [&](QVariantMap &map) {
        if (hasNode(map, nodeID) && map.contains("bodyHTML")) map["bodyHTML"] = html;
        return true;
    }).toList();
}

void applyRemoval(PRDetails &details, const QString &nodeID) {
    for (ReviewThread &thread : details.threads) {
        thread.comments.removeIf([&](const ThreadComment &comment) { return comment.meta.value("nodeID") == nodeID; });
    }
    details.threads.removeIf([](const ReviewThread &thread) { return thread.comments.isEmpty(); });
    details.timeline = patched(details.timeline, [&](QVariantMap &map) {
        if (hasNode(map, nodeID)) return false;
        // A thread whose only comment went goes with it.
        return !(isThreadMap(map) && map.value("comments").toList().isEmpty());
    }).toList();
}

void applyReaction(PRDetails &details, const QString &nodeID, const QString &content, bool reacted) {
    applyMeta(details, nodeID, [&](QVariantMap &meta) {
        QVariantList reactions;
        bool found = false;
        for (const QVariant &entry : meta.value("reactions").toList()) {
            QVariantMap reaction = entry.toMap();
            if (reaction.value("content") == content) {
                found = true;
                reaction["count"] = reaction.value("count").toInt() + (reacted ? 1 : -1);
                reaction["viewerReacted"] = reacted;
            }
            if (reaction.value("count").toInt() > 0) reactions.append(reaction);
        }
        if (!found && reacted) {
            QString emoji;
            for (const auto &[name, symbol] : GitHub::reactionEmoji()) {
                if (name == content) emoji = symbol;
            }
            reactions.append(QVariantMap{{"content", content}, {"count", 1}, {"viewerReacted", true}, {"emoji", emoji}});
        }
        meta["reactions"] = reactions;
    });
}

void applyReply(PRDetails &details, const QString &threadID, const ThreadComment &comment) {
    for (ReviewThread &thread : details.threads) {
        if (thread.id == threadID) thread.comments.append(comment);
    }
    details.timeline = patched(details.timeline, [&](QVariantMap &map) {
        if (isThreadMap(map) && map.value("id") == threadID) {
            QVariantList comments = map.value("comments").toList();
            comments.append(commentMap(comment));
            map["comments"] = comments;
        }
        return true;
    }).toList();
}

QString approvalName(Approval approval) {
    return approval == Approval::Full ? QStringLiteral("full") : approval == Approval::Mine ? QStringLiteral("mine") : QStringLiteral("none");
}

QStringList pathsOf(const QList<PRFile> &files) {
    QStringList paths;
    for (const PRFile &file : files) paths.append(file.path);
    return paths;
}

QVariantMap draftVariant(const DraftComment &draft) {
    return {{"id", draft.id}, {"key", draft.key.encoded()}, {"path", draft.key.path}, {"body", draft.body}, {"lineLabel", draft.lineLabel()},
            {"isRange", draft.start.has_value()}};
}

} // namespace

PRStore::PRStore(PRRef ref, QObject *parent) : QObject(parent), ref(std::move(ref)) {
    rowTimer.setSingleShot(true);
    rowTimer.setInterval(0);
    connect(&rowTimer, &QTimer::timeout, this, &PRStore::rebuildRows);
    Prefs &prefs = Prefs::shared();
    connect(&prefs, &Prefs::groupFilesChanged, this, [this] { scheduleRows(); });
    connect(&prefs, &Prefs::dimTestsChanged, this, [this] { scheduleRows(); });
    connect(&prefs, &Prefs::hideWhitespaceChanged, this, [this] {
        for (const PRFile &file : std::as_const(files)) emit displayChanged(file.path);
        updateFind();
    });
}

// MARK: Loading

void PRStore::loadIfNeeded() {
    if (started) return;
    started = true;
    load();
}

void PRStore::reload() {
    started = true;
    load();
}

void PRStore::reloadIfLoaded() {
    if (loadState == QLatin1String("loaded")) load();
}

void PRStore::clearActionError() { setActionError({}); }

void PRStore::setActionError(const QString &message) {
    if (actionError == message) return;
    actionError = message;
    emit actionErrorChanged();
}

Task<void> PRStore::load() {
    if (!details) {
        loadState = QStringLiteral("loading");
        emit loadStateChanged();
        // Stale while revalidate: if everything GitHub said about this pull request last time is still on
        // disk, show that at once. The fetch below then replaces it, the same way a reload does.
        stale = true;
        co_await show(&GitHub::cached());
        stale = false;
    }
    refreshes++;
    emit refreshingChanged();
    const QString failure = co_await show(&GitHub::shared());
    refreshes--;
    emit refreshingChanged();
    if (failure.isEmpty()) co_return;
    if (!details) {
        loadState = QStringLiteral("failed");
        loadError = failure;
        emit loadStateChanged();
    } else {
        // What is on screen stays; it is only older than it should be.
        setActionError(failure);
    }
}

Task<QString> PRStore::show(GitHub *github) {
    QString failure;
    try {
        // Started together, so the three requests overlap.
        auto detailsTask = github->details(ref);
        auto filesTask = github->files(ref);
        auto viewedTask = github->viewedPaths(ref);
        const PRDetails loaded = co_await detailsTask;
        const QList<PRFile> loadedFiles = co_await filesTask;
        const QSet<QString> loadedViewed = co_await viewedTask;
        // Nothing is replaced until all three have arrived.
        files = loadedFiles;
        viewed = loadedViewed;
        setDetails(loaded);
        const QStringList paths = pathsOf(files);
        expanded.intersect(QSet<QString>(paths.begin(), paths.end()));
        displayCache.clear();
        loadState = QStringLiteral("loaded");
        loadError.clear();
        emit loadStateChanged();
        emit filesChanged();
        emit viewedChanged();
        for (const QString &path : paths) emit displayChanged(path);

        const QString debugExpand = qEnvironmentVariable("REVIEWNICORN_DEBUG_EXPAND");
        const bool expandSet = qEnvironmentVariableIsSet("REVIEWNICORN_DEBUG_EXPAND");
        if (expandSet && debugExpand != QLatin1String("notes")) expandAll();
        restoreAnalysis();
        restoreGroups();
        // "notes" expands only the shortest file the AI left notes on, so a note is in view without scrolling.
        if (debugExpand == QLatin1String("notes")) {
            const PRFile *noted = nullptr;
            for (const PRFile &file : std::as_const(files)) {
                if (analyses.value(file.path).notes.isEmpty()) continue;
                if (!noted || file.lineCount() < noted->lineCount()) noted = &file;
            }
            if (noted) {
                expanded = {noted->path};
                selectedCategories = {analyses.value(noted->path).category};
                emit filtersChanged();
            }
        }
        scheduleRows();
        updateFind();
        if (stale) {
            // Finished before the fetch starts, so an old answer can't land on top of a new one. The merge
            // box waits for GitHub: whether a pull request can merge isn't something to show from memory.
            co_await loadApproval(github);
            co_await loadOwners(github, loaded, paths);
        } else {
            applyDebugDiffOptions();
            loadMerge();
            loadApproval(github);
            loadOwners(github, loaded, paths);
        }
    } catch (const std::exception &error) {
        failure = describe(error);
    }
    co_return failure;
}

Task<void> PRStore::loadOwners(GitHub *github, PRDetails details, QStringList paths) {
    ownedFiles = co_await github->ownedFiles(ref, details.baseRefName, details.viewerLogin, paths);
    if (ownedFiles.isEmpty() && onlyOwnedFlag) {
        onlyOwnedFlag = false;
        emit filtersChanged();
    }
    emit ownersChanged();
    scheduleRows();
    const auto outstanding = co_await github->outstandingOwners(ref, details.baseRefName, paths, details.reviewerLogins(Reviewer::Approved));
    ownersKnown = outstanding.has_value();
    outstandingOwnerList = outstanding ? QStringList(outstanding->begin(), outstanding->end()) : QStringList();
    outstandingOwnerList.sort();
    emit ownersChanged();
}

/// Dev aid: REVIEWNICORN_DEBUG_DIFF takes a comma-separated list of things to do to the first expanded
/// file once the PR has loaded, so a window snapshot can show them without any clicking:
/// `reveal` (context around its first hunk), `find=<text>`, `whole` (the whole-file sheet), `ask` (the Ask Claude sheet),
/// `compose` (a comment box on its first commentable line).
Task<void> PRStore::applyDebugDiffOptions() {
    const QString options = qEnvironmentVariable("REVIEWNICORN_DEBUG_DIFF");
    if (options.isEmpty()) co_return;
    const PRFile *found = nullptr;
    for (const PRFile &candidate : std::as_const(files)) {
        if (expanded.contains(candidate.path) && candidate.hasPatch) {
            found = &candidate;
            break;
        }
    }
    if (!found) co_return;
    const PRFile target = *found;
    for (const QString &option : options.split(u',')) {
        if (option == QLatin1String("reveal")) {
            const PRFile shown = displayFile(target);
            if (!shown.hunks.isEmpty() && shown.hunks.first().gapAbove) {
                const auto gap = *shown.hunks.first().gapAbove;
                co_await revealLines(target, qMax(gap.first, gap.second - 5), gap.second);
            }
            const PRFile after = displayFile(target);
            if (after.tail) co_await revealLines(target, after.tail->from, after.tail->from + 4);
        } else if (option == QLatin1String("whole")) {
            showWholeFile(target.path);
        } else if (option == QLatin1String("ask")) {
            ask(target.path);
        } else if (option == QLatin1String("compose")) {
            for (const DiffHunk &hunk : target.hunks) {
                for (const DiffLine &line : hunk.lines) {
                    if (const auto anchor = line.anchor(); anchor && !composing && line.kind != DiffLine::Context) {
                        beginComposing(LineKey{target.path, anchor->first, anchor->second}.encoded());
                    }
                }
            }
        } else if (option.startsWith(QLatin1String("find="))) {
            findVisible = true;
            emit findVisibleChanged();
            setFindQuery(option.mid(5));
            // Go to a match in the middle, once the list is on screen to scroll, so the snapshot shows
            // a jump into a file that was nowhere near the visible area.
            co_await sleepMs(3000);
            findStep(int(findMatches.size()) / 2);
        }
    }
}

void PRStore::setDetails(const PRDetails &loaded) {
    details = loaded;
    threadsByKey.clear();
    for (const ReviewThread &thread : loaded.threads) {
        if (const auto key = thread.key()) threadsByKey[*key].append(thread);
    }
    QVariantList reviewers;
    for (const Reviewer &reviewer : loaded.reviewers) reviewers.append(reviewer.toVariant());
    detailsMap = {
        {"nodeID", loaded.nodeID},
        {"id", loaded.ref.id()},
        {"number", loaded.ref.number},
        {"repoPath", loaded.ref.repoPath()},
        {"title", loaded.title},
        {"body", loaded.body},
        {"bodyHTML", loaded.bodyHTML},
        {"descriptionMeta", loaded.descriptionMeta},
        {"state", loaded.state},
        {"isDraft", loaded.isDraft},
        {"isInMergeQueue", loaded.isInMergeQueue},
        {"url", loaded.url},
        {"author", loaded.author.toVariant()},
        {"createdAt", loaded.createdAt.toMSecsSinceEpoch()},
        {"baseRefName", loaded.baseRefName},
        {"headRefName", loaded.headRefName},
        {"headSHA", loaded.headSHA},
        {"additions", loaded.additions},
        {"deletions", loaded.deletions},
        {"reviewDecision", loaded.reviewDecision},
        {"viewerLogin", loaded.viewerLogin},
        {"timeline", loaded.timeline},
        {"stack", loaded.stack},
        {"reviewers", reviewers},
        {"checks", loaded.checks},
    };
    QList<QVariantMap> timeline;
    for (const QVariant &item : loaded.timeline) timeline.append(item.toMap());
    timelineModel.setItems(timeline);
    threadsRevision++;
    emit detailsChanged();
    emit threadsChanged();
    scheduleRows();
}

Task<void> PRStore::reloadDetails() {
    QString failure;
    try {
        setDetails(co_await GitHub::shared().details(ref));
    } catch (const std::exception &error) {
        failure = describe(error);
    }
    if (!failure.isEmpty()) setActionError(failure);
    // Approval and outstanding code owners are worked out from the reviews, so they follow every reload:
    // approving used to leave "awaiting review" beside the viewer's own team until the next full reload.
    if (details) loadOwners(&GitHub::shared(), *details, pathsOf(files));
    co_await loadApproval();
}

Task<void> PRStore::loadApproval(GitHub *github) {
    if (!details) co_return;
    if (!github) github = &GitHub::shared();
    const PRDetails current = *details;
    const Approval result = co_await github->approval(ref, current.baseRefName, current.reviewDecision,
                                                               current.reviewerLogins(Reviewer::Approved),
                                                               current.reviewerLogins(Reviewer::ChangesRequested),
                                                               pathsOf(files), current.viewerLogin);
    approval = approvalName(result);
    emit approvalChanged();
}

/// Loads the merge status. GitHub works out mergeability in the background and answers "unknown"
/// until it has, so an open PR is asked about again for a short while.
Task<void> PRStore::loadMerge() {
    mergePoll.cancel();
    QVariantMap info;
    try {
        info = co_await GitHub::shared().mergeInfo(ref);
    } catch (const std::exception &) {
        co_return;
    }
    mergeInfo = info;
    emit mergeInfoChanged();
    if (info.value("mergeable") != QLatin1String("unknown") || !details || details->state != QLatin1String("OPEN")) co_return;
    mergePoll = CancelToken();
    pollMerge(mergePoll);
}

Task<void> PRStore::pollMerge(CancelToken cancel) {
    for (int attempt = 0; attempt < 6; attempt++) {
        co_await sleepMs(2000);
        if (cancel.cancelled()) co_return;
        QVariantMap info;
        try {
            info = co_await GitHub::shared().mergeInfo(ref);
        } catch (const std::exception &) {
            co_return;
        }
        if (cancel.cancelled()) co_return;
        mergeInfo = info;
        emit mergeInfoChanged();
        if (info.value("mergeable") != QLatin1String("unknown")) co_return;
    }
}

// MARK: Merging and conversation

Task<void> PRStore::act(Action action, ActionArgs args, bool reloadMerge, QJSValue done) {
    if (!details) {
        finish(done, false);
        co_return;
    }
    const PRDetails current = *details;
    // What can be drawn before GitHub answers is drawn now, and whoever asked is told it is done.
    const QString nodeID = args.meta.value("nodeID").toString();
    bool shown = true;
    switch (action) {
    case Action::Edit: change([&](PRDetails &next) { applyBody(next, nodeID, args.text); }); break;
    case Action::Remove: change([&](PRDetails &next) { applyRemoval(next, nodeID); }); break;
    case Action::React: change([&](PRDetails &next) { applyReaction(next, nodeID, args.text, args.flag); }); break;
    case Action::Comment:
        // Closing or reopening along with the comment waits for GitHub: the sidebar is refreshed after it.
        shown = !args.text.isEmpty() && args.setOpen < 0;
        if (shown) {
            change([&](PRDetails &next) {
                next.timeline.append(QVariantMap{{"kind", "comment"}, {"id", pendingID()}, {"author", viewer().toVariant()},
                                                 {"bodyHTML", roughHtml(args.text)}, {"date", QDateTime::currentMSecsSinceEpoch()},
                                                 {"meta", QVariantMap()}});
            });
        }
        break;
    default: shown = false; break;
    }
    if (shown) {
        finish(done, true);
        done = QJSValue();
    }

    GitHub &github = GitHub::shared();
    const bool stacked = !current.stack.isEmpty();
    // Merging before GitHub says it is ready is merging past the rules.
    const bool bypassing = !mergeInfo.value("isReady").toBool();
    QString failure;
    try {
        switch (action) {
        case Action::Edit: co_await github.edit(args.meta, args.text); break;
        case Action::Remove: co_await github.remove(args.meta); break;
        case Action::React: co_await github.setReaction(args.text, args.meta, args.flag); break;
        // A pull request in a stack merges through its own call, which takes the ones below it along.
        case Action::Merge:
            if (stacked && !args.flag) co_await github.mergeStack(ref, args.method, current.headSHA, args.headline, args.body, false, bypassing);
            else co_await github.merge(current.nodeID, args.method, current.headSHA, args.headline, args.body, args.flag, stacked);
            if (!args.flag) emit mergedByViewer();
            break;
        case Action::DisableAutoMerge: co_await github.disableAutoMerge(current.nodeID, stacked); break;
        case Action::Enqueue:
            if (stacked) co_await github.mergeStack(ref, {}, current.headSHA, {}, {}, true, false);
            else co_await github.enqueue(current.nodeID, current.headSHA);
            break;
        case Action::Dequeue: co_await github.dequeue(args.text); break;
        case Action::UpdateBranch: co_await github.updateBranch(current.nodeID, current.headSHA); break;
        case Action::MarkReady: co_await github.markReady(current.nodeID); break;
        case Action::Comment:
            if (!args.text.isEmpty()) co_await github.addIssueComment(current.nodeID, args.text);
            if (args.setOpen >= 0) co_await github.setOpen(args.setOpen == 1, current.nodeID);
            break;
        }
    } catch (const std::exception &error) {
        failure = describe(error);
    }
    if (!failure.isEmpty()) {
        if (shown) {
            setDetails(current);
            if (action == Action::Edit || action == Action::Comment) failure = keepingText(failure, args.text);
        }
        setActionError(failure);
        finish(done, false);
        co_return;
    }
    if (reloadMerge) {
        auto status = loadMerge();
        auto reloaded = reloadDetails();
        co_await status;
        co_await reloaded;
    } else {
        co_await reloadDetails();
    }
    finish(done, true);
}

void PRStore::change(const std::function<void(PRDetails &)> &apply) {
    if (!details) return;
    PRDetails next = *details;
    apply(next);
    setDetails(next);
}

User PRStore::viewer() const {
    if (!details) return {};
    // The viewer's picture, if they already appear somewhere in the pull request.
    if (details->author.login == details->viewerLogin) return details->author;
    for (const ReviewThread &thread : details->threads) {
        for (const ThreadComment &comment : thread.comments) {
            if (comment.author.login == details->viewerLogin) return comment.author;
        }
    }
    return User{details->viewerLogin, QStringLiteral("https://github.com/%1.png?size=64").arg(details->viewerLogin)};
}

QString PRStore::keepingText(const QString &failure, const QString &text) const {
    if (text.trimmed().isEmpty()) return failure;
    // The box it was typed in has already been cleared, so it is kept somewhere it can be got back from.
    QGuiApplication::clipboard()->setText(text);
    return failure + QStringLiteral("\n\nWhat you wrote has been copied to the clipboard.");
}

void PRStore::edit(QVariantMap meta, QString body, QJSValue done) {
    ActionArgs args;
    args.meta = meta;
    args.text = body.trimmed();
    act(Action::Edit, args, false, done);
}

void PRStore::remove(QVariantMap meta, QJSValue done) {
    ActionArgs args;
    args.meta = meta;
    act(Action::Remove, args, false, done);
}

void PRStore::toggleReaction(QString content, QVariantMap meta) {
    bool reacted = false;
    for (const QVariant &reaction : meta.value("reactions").toList()) {
        const QVariantMap map = reaction.toMap();
        if (map.value("content") == content && map.value("viewerReacted").toBool()) reacted = true;
    }
    ActionArgs args;
    args.meta = meta;
    args.text = content;
    args.flag = !reacted;
    act(Action::React, args, false, {});
}

void PRStore::merge(QString method, QString headline, QString body, bool automatic, QJSValue done) {
    ActionArgs args;
    args.method = method;
    args.headline = headline.trimmed();
    args.body = body.trimmed();
    args.flag = automatic;
    act(Action::Merge, args, true, done);
}

void PRStore::disableAutoMerge(QJSValue done) { act(Action::DisableAutoMerge, {}, true, done); }
void PRStore::enqueue(QJSValue done) { act(Action::Enqueue, {}, true, done); }
void PRStore::updateBranch(QJSValue done) { act(Action::UpdateBranch, {}, true, done); }
void PRStore::markReady(QJSValue done) { act(Action::MarkReady, {}, true, done); }

void PRStore::dequeue(QJSValue done) {
    const QString entry = mergeInfo.value("queueEntry").toMap().value("id").toString();
    if (entry.isEmpty()) {
        finish(done, false);
        return;
    }
    ActionArgs args;
    args.text = entry;
    act(Action::Dequeue, args, true, done);
}

void PRStore::comment(QString body, int setOpen, QJSValue done) {
    ActionArgs args;
    args.text = body.trimmed();
    args.setOpen = setOpen;
    if (args.text.isEmpty() && setOpen < 0) {
        finish(done, false);
        return;
    }
    act(Action::Comment, args, true, done);
}

// MARK: Analysis

bool PRStore::isStale(const PRFile &file) const {
    return analyses.contains(file.path) && analysedSHAs.value(file.path) != file.sha;
}

QHash<int, QList<FileNote>> PRStore::notePins(const PRFile &file) const {
    const auto found = analyses.constFind(file.path);
    if (found == analyses.constEnd() || found->notes.isEmpty() || isStale(file)) return {};
    return file.notePins(found->notes);
}

QList<PRFile> PRStore::filesNeedingAnalysis() const {
    QList<PRFile> result;
    for (const PRFile &file : files) {
        if (!analyses.contains(file.path) || isStale(file)) result.append(file);
    }
    return result;
}

void PRStore::setAnalysisStatus(const QString &state, const QString &message) {
    analysisState = state;
    analysisMessage = message;
    emit analysisChanged();
}

/// Loads the stored analysis after a (re)load, then analyses any files that are new or have changed,
/// so new commits are picked up automatically.
void PRStore::restoreAnalysis() {
    if (!details) return;
    if (analysing && analysingHead == details->headSHA) return;
    analysisCancel.cancel();
    analysing = false;

    const auto cache = AnalysisCache::load(ref);
    analyses.clear();
    analysedSHAs.clear();
    for (const PRFile &file : std::as_const(files)) {
        if (!cache) break;
        const auto entry = cache->entries.constFind(file.path);
        if (entry == cache->entries.constEnd()) continue;
        analyses.insert(file.path, entry->analysis);
        analysedSHAs.insert(file.path, entry->sha);
    }
    analysedHead = cache ? cache->headSHA : QString();
    notesRevision++;
    emit notesChanged();
    scheduleRows();
    runAnalysis();
}

void PRStore::startAnalysis(bool force) {
    analysisCancel.cancel();
    analysing = false;
    if (force) {
        AnalysisCache::clear(ref);
        analyses.clear();
        analysedSHAs.clear();
        notesRevision++;
        emit notesChanged();
        scheduleRows();
        startGrouping(true);
    }
    runAnalysis();
}

void PRStore::saveAnalysis() {
    if (analysedHead.isEmpty()) return;
    AnalysisCache::Stored stored;
    stored.promptVersion = Analysis::promptVersion;
    stored.headSHA = analysedHead;
    for (auto it = analyses.constBegin(); it != analyses.constEnd(); ++it) {
        const auto sha = analysedSHAs.constFind(it.key());
        if (sha != analysedSHAs.constEnd()) stored.entries.insert(it.key(), {*sha, it.value()});
    }
    AnalysisCache::save(ref, stored);
}

void PRStore::runAnalysis() {
    // A pull request shown from disk may have moved on; the AI waits for what GitHub says now.
    if (!details || stale) return;
    // Dev aid: REVIEWNICORN_NO_AI keeps Claude out of it, for looking at real pull requests without spending anything.
    if (qEnvironmentVariableIsSet("REVIEWNICORN_NO_AI")) return;
    const QList<PRFile> targets = filesNeedingAnalysis();
    if (targets.isEmpty()) {
        if (analysedHead != details->headSHA) {
            analysedHead = details->headSHA;
            saveAnalysis();
        }
        setAnalysisStatus(QStringLiteral("done"));
        return;
    }
    setAnalysisStatus(QStringLiteral("working"), QStringLiteral("Preparing…"));
    analysingHead = details->headSHA;
    analysing = true;
    analysisCancel = CancelToken();
    analyse(targets, files, *details, Prefs::shared().claudeModel(), analysisCancel);
}

Task<void> PRStore::analyse(QList<PRFile> targets, QList<PRFile> allFiles, PRDetails details, QString model, CancelToken cancel) {
    const QString head = details.headSHA;
    QHash<QString, QString> shas;
    for (const PRFile &file : std::as_const(allFiles)) {
        if (!shas.contains(file.path)) shas.insert(file.path, file.sha);
    }
    const QPointer<PRStore> self(this);
    auto remaining = [self, targets] {
        int count = 0;
        for (const PRFile &file : targets) {
            if (!self->analyses.contains(file.path) || self->isStale(file)) count++;
        }
        return count;
    };
    QString failure;
    try {
        const QString worktree = co_await RepoManager::worktree(ref, head, [self, cancel](QString message) {
            if (self && !cancel.cancelled() && self->analysisState == QLatin1String("working")) {
                self->setAnalysisStatus(QStringLiteral("working"), message);
            }
        }, cancel);
        cancel.check();
        setAnalysisStatus(QStringLiteral("working"), QStringLiteral("Analysing %1 files…").arg(targets.size()));
        co_await Claude::analyseAll(targets, allFiles, details, worktree, model, cancel,
                                    [self, cancel, shas, head, remaining, total = targets.size()](QHash<QString, FileAnalysis> batch) {
            if (!self || cancel.cancelled()) return;
            for (auto it = batch.constBegin(); it != batch.constEnd(); ++it) {
                self->analyses.insert(it.key(), it.value());
                self->analysedSHAs.insert(it.key(), shas.value(it.key()));
                emit self->displayChanged(it.key());
            }
            self->analysedHead = head;
            self->saveAnalysis();
            self->notesRevision++;
            emit self->notesChanged();
            self->scheduleRows();
            self->setAnalysisStatus(QStringLiteral("working"), QStringLiteral("Analysing %1 of %2 files…").arg(remaining()).arg(total));
        });
        cancel.check();
        const int left = remaining();
        if (left == 0) {
            setAnalysisStatus(QStringLiteral("done"));
        } else {
            setAnalysisStatus(QStringLiteral("failed"), QStringLiteral("%1 files weren't analysed").arg(left));
        }
    } catch (const Cancelled &) {
    } catch (const std::exception &error) {
        failure = describe(error);
    }
    if (cancel.cancelled()) co_return;
    if (!failure.isEmpty()) setAnalysisStatus(QStringLiteral("failed"), failure);
    analysing = false;
}

// MARK: Grouping

void PRStore::setGroupingStatus(const QString &state, const QString &message) {
    groupingState = state;
    groupingMessage = message;
    emit groupingChanged();
}

/// Loads the stored groups after a (re)load. If they were made from other versions of the files they are
/// still shown, since most of them will still be right, while new ones are worked out.
void PRStore::restoreGroups() {
    const auto stored = GroupCache::load(ref);
    groups = stored ? Grouping::tidy(stored->groups, pathsOf(files)) : QList<FileGroup>();
    scheduleRows();
    if (stored && stored->signature == Grouping::signature(files)) {
        if (!grouping) setGroupingStatus(QStringLiteral("done"));
    } else {
        startGrouping();
    }
}

void PRStore::startGrouping(bool force) {
    // Dev aid: REVIEWNICORN_NO_AI keeps Claude out of it, for looking at real pull requests without spending anything.
    if (qEnvironmentVariableIsSet("REVIEWNICORN_NO_AI")) return;
    if (!details || stale) return;
    const QString signature = Grouping::signature(files);
    if (!force && grouping && groupingSignature == signature) return;
    groupingCancel.cancel();
    grouping = false;
    if (force) {
        GroupCache::clear(ref);
        groups.clear();
        scheduleRows();
    }
    // One file can't be grouped.
    if (files.size() <= 1) {
        groups.clear();
        scheduleRows();
        setGroupingStatus(QStringLiteral("done"));
        return;
    }
    setGroupingStatus(QStringLiteral("working"), QStringLiteral("Grouping files…"));
    groupingSignature = signature;
    grouping = true;
    groupingCancel = CancelToken();
    group(files, analyses, *details, signature, Prefs::shared().claudeModel(), groupingCancel);
}

Task<void> PRStore::group(QList<PRFile> targets, QHash<QString, FileAnalysis> known, PRDetails details, QString signature,
                          QString model, CancelToken cancel) {
    QString failure;
    try {
        const QString worktree = co_await RepoManager::worktree(ref, details.headSHA, [](QString) {}, cancel);
        cancel.check();
        const QList<FileGroup> result = co_await Claude::group(targets, known, details, worktree, model, cancel);
        cancel.check();
        GroupCache::save(ref, signature, result);
        groups = result;
        scheduleRows();
        setGroupingStatus(QStringLiteral("done"));
    } catch (const Cancelled &) {
    } catch (const std::exception &error) {
        failure = describe(error);
    }
    if (cancel.cancelled()) co_return;
    if (!failure.isEmpty()) setGroupingStatus(QStringLiteral("failed"), failure);
    grouping = false;
}

void PRStore::toggleGroup(int number) {
    const bool nowCollapsed = !collapsedGroups.remove(number);
    if (nowCollapsed) collapsedGroups.insert(number);
    scheduleRows();
    if (nowCollapsed) emit groupCollapsed(number);
}

void PRStore::expandGroups() {
    collapsedGroups.clear();
    scheduleRows();
}

void PRStore::collapseGroups() {
    const QList<int> numbers = groupPaths.keys();
    QList<int> newlyCollapsed;
    for (int number : numbers) {
        if (!collapsedGroups.contains(number)) newlyCollapsed.append(number);
    }
    collapsedGroups = QSet<int>(numbers.begin(), numbers.end());
    scheduleRows();
    for (int number : newlyCollapsed) emit groupCollapsed(number);
}

void PRStore::expandUnviewedGroups() {
    QList<int> newlyCollapsed;
    for (auto it = groupPaths.constBegin(); it != groupPaths.constEnd(); ++it) {
        const bool allViewed = std::all_of(it->constBegin(), it->constEnd(), [&](const QString &path) { return viewed.contains(path); });
        if (allViewed && !collapsedGroups.contains(it.key())) newlyCollapsed.append(it.key());
    }
    collapsedGroups.clear();
    for (auto it = groupPaths.constBegin(); it != groupPaths.constEnd(); ++it) {
        const bool allViewed = std::all_of(it->constBegin(), it->constEnd(), [&](const QString &path) { return viewed.contains(path); });
        if (allViewed) collapsedGroups.insert(it.key());
    }
    scheduleRows();
    for (int number : newlyCollapsed) emit groupCollapsed(number);
}

void PRStore::toggleGroupViewed(int number) {
    const QStringList paths = groupPaths.value(number);
    QStringList unviewed;
    for (const QString &path : paths) {
        if (!viewed.contains(path)) unviewed.append(path);
    }
    const bool markingViewed = !unviewed.isEmpty();
    // The whole group collapses, so the group's collapsed row is kept in view instead of individual files.
    for (const QString &path : unviewed.isEmpty() ? paths : unviewed) toggleViewed(path, false);
    if (markingViewed) {
        const bool wasCollapsed = collapsedGroups.contains(number);
        collapsedGroups.insert(number);
        scheduleRows();
        if (!wasCollapsed) emit groupCollapsed(number);
    }
}

// MARK: Files

const PRFile *PRStore::file(const QString &path) const {
    for (const PRFile &candidate : files) {
        if (candidate.path == path) return &candidate;
    }
    return nullptr;
}

int PRStore::viewedCount() const {
    int count = 0;
    for (const PRFile &file : files) count += viewed.contains(file.path) ? 1 : 0;
    return count;
}

QString PRStore::emphasis(const PRFile &file) const {
    if (Prefs::shared().dimTests() && file.isTest()) return QStringLiteral("low");
    const auto found = analyses.constFind(file.path);
    if (found == analyses.constEnd()) return QStringLiteral("normal");
    switch (found->category) {
    case FileCategory::Risky:
    case FileCategory::Important: return QStringLiteral("high");
    case FileCategory::Trivial: return QStringLiteral("low");
    case FileCategory::Routine: break;
    }
    return QStringLiteral("normal");
}

/// Sort position under "Riskiest first"; de-emphasised tests sort with trivial files.
int PRStore::rank(const PRFile &file) const {
    if (Prefs::shared().dimTests() && file.isTest()) return Category::rank(FileCategory::Trivial);
    const auto found = analyses.constFind(file.path);
    return found == analyses.constEnd() ? 99 : Category::rank(found->category);
}

QList<PRFile> PRStore::visibleFiles() const {
    QList<PRFile> result;
    for (const PRFile &file : files) {
        if (onlyOwnedFlag && !ownedFiles.contains(file.path)) continue;
        if (!selectedCategories.isEmpty()) {
            // With a category filter on, files not yet analysed are hidden too.
            const auto found = analyses.constFind(file.path);
            if (found == analyses.constEnd() || !selectedCategories.contains(found->category)) continue;
        }
        result.append(file);
    }
    return result;
}

QList<PRFile> PRStore::trivialUnviewed() const {
    QList<PRFile> result;
    for (const PRFile &file : files) {
        const auto found = analyses.constFind(file.path);
        if (found != analyses.constEnd() && found->category == FileCategory::Trivial && !isStale(file) && !viewed.contains(file.path)) {
            result.append(file);
        }
    }
    return result;
}

QVariantMap PRStore::categoryCounts() const {
    QVariantMap counts;
    for (FileCategory category : Category::all) counts.insert(Category::name(category), 0);
    for (const PRFile &file : files) {
        const auto found = analyses.constFind(file.path);
        if (found == analyses.constEnd()) continue;
        const QString name = Category::name(found->category);
        counts[name] = counts[name].toInt() + 1;
    }
    return counts;
}

QStringList PRStore::selectedCategoryNames() const {
    QStringList names;
    for (FileCategory category : Category::all) {
        if (selectedCategories.contains(category)) names.append(Category::name(category));
    }
    return names;
}

QVariantMap PRStore::fileRow(const PRFile &file, int depth) const {
    const auto analysis = analyses.constFind(file.path);
    const bool analysed = analysis != analyses.constEnd();
    int threadCount = 0, unresolved = 0;
    if (details) {
        for (const ReviewThread &thread : details->threads) {
            if (thread.path != file.path) continue;
            threadCount++;
            unresolved += thread.isResolved ? 0 : 1;
        }
    }
    int draftCount = 0;
    for (const DraftComment &draft : draftComments) draftCount += draft.key.path == file.path ? 1 : 0;
    return {
        {"id", file.path},
        {"kind", "file"},
        {"path", file.path},
        {"name", file.fileName()},
        {"directory", file.path.contains(u'/') ? file.path.section(u'/', 0, -2) : QString()},
        {"previousPath", file.previousPath},
        {"depth", depth},
        {"status", file.status},
        {"additions", file.additions},
        {"deletions", file.deletions},
        {"hasPatch", file.hasPatch},
        {"lineCount", file.lineCount()},
        {"viewed", viewed.contains(file.path)},
        {"expanded", expanded.contains(file.path)},
        {"largeShown", largeDiffsShown.contains(file.path)},
        {"category", analysed ? Category::name(analysis->category) : QString()},
        {"summary", analysed ? analysis->summary : QString()},
        {"noteCount", analysed && !isStale(file) ? int(analysis->notes.size()) : 0},
        {"stale", isStale(file)},
        {"emphasis", emphasis(file)},
        {"isTest", file.isTest()},
        {"owner", ownedFiles.value(file.path)},
        {"threadCount", threadCount},
        {"unresolvedCount", unresolved},
        {"draftCount", draftCount},
    };
}

/// Visible files arranged as a directory tree, flattened for display. Chains of single-child directories
/// are merged into one row, and collapsed directories hide their contents. `scope` names the tree, so
/// that the same folder appearing in two groups' trees is two rows, each collapsed on its own.
QList<QVariantMap> PRStore::tree(const QList<PRFile> &shown, const QString &scope) const {
    struct Node {
        std::map<QString, std::unique_ptr<Node>> directories;
        QList<PRFile> files;
    };
    struct Summary {
        int count = 0;
        int rank = 99;
        std::optional<FileCategory> top;
    };
    Node root;
    for (const PRFile &file : shown) {
        Node *node = &root;
        QStringList parts = file.path.split(u'/', Qt::SkipEmptyParts);
        parts.removeLast();
        for (const QString &part : std::as_const(parts)) {
            auto &next = node->directories[part];
            if (!next) next = std::make_unique<Node>();
            node = next.get();
        }
        node->files.append(file);
    }

    QCollator collator;
    collator.setNumericMode(true);
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    QList<QVariantMap> items;

    std::function<Summary(const Node &)> summary = [&](const Node &node) {
        Summary result;
        result.count = int(node.files.size());
        for (const PRFile &file : node.files) {
            result.rank = qMin(result.rank, rank(file));
            const auto found = analyses.constFind(file.path);
            if (found != analyses.constEnd() && (!result.top || Category::rank(found->category) < Category::rank(*result.top))) {
                result.top = found->category;
            }
        }
        for (const auto &[name, child] : node.directories) {
            const Summary inner = summary(*child);
            result.count += inner.count;
            result.rank = qMin(result.rank, inner.rank);
            if (inner.top && (!result.top || Category::rank(*inner.top) < Category::rank(*result.top))) result.top = inner.top;
        }
        return result;
    };

    std::function<void(const Node &, const QString &, int)> walk = [&](const Node &node, const QString &prefix, int depth) {
        struct Entry {
            QString name;
            const Node *node;
            Summary info;
        };
        QList<Entry> directories;
        for (const auto &[name, child] : node.directories) directories.append({name, child.get(), summary(*child)});
        std::stable_sort(directories.begin(), directories.end(), [&](const Entry &a, const Entry &b) {
            if (sortByAttentionFlag && a.info.rank != b.info.rank) return a.info.rank < b.info.rank;
            return collator.compare(a.name, b.name) < 0;
        });
        for (const Entry &entry : std::as_const(directories)) {
            QString name = entry.name;
            const Node *child = entry.node;
            while (child->files.isEmpty() && child->directories.size() == 1) {
                name += u'/' + child->directories.begin()->first;
                child = child->directories.begin()->second.get();
            }
            const QString path = prefix + name;
            const QString key = scope + scopeSeparator + path;
            const bool collapsed = collapsedDirectories.contains(key);
            items.append({
                {"id", QStringLiteral("dir:") + key},
                {"kind", "directory"},
                {"key", key},
                {"name", name},
                {"depth", depth},
                {"fileCount", entry.info.count},
                {"top", entry.info.top ? Category::name(*entry.info.top) : QString()},
                {"collapsed", collapsed},
            });
            if (!collapsed) walk(*child, path + u'/', depth + 1);
        }
        QList<PRFile> ordered = node.files;
        if (sortByAttentionFlag) {
            std::stable_sort(ordered.begin(), ordered.end(), [&](const PRFile &a, const PRFile &b) { return rank(a) < rank(b); });
        }
        for (const PRFile &file : std::as_const(ordered)) items.append(fileRow(file, depth));
    };
    walk(root, QString(), 0);
    return items;
}

/// The file list is numbered groups, each with its own tree, when there is something to group by; otherwise
/// one tree. Files that no group covers, because they arrived since, come last under their own heading.
/// Groups with no visible files are left out, and the others keep their numbers.
void PRStore::rebuildRows() {
    const QList<PRFile> visible = visibleFiles();
    QList<QVariantMap> items;
    groupPaths.clear();
    groupsShown = Prefs::shared().groupFiles() && groups.size() > 1;
    if (groupsShown) {
        QSet<QString> grouped;
        auto section = [&](int number, const QString &title, const QString &description, const QStringList &paths, const QList<PRFile> &shown) {
            groupPaths.insert(number, paths);
            int viewedInGroup = 0;
            for (const QString &path : paths) viewedInGroup += viewed.contains(path) ? 1 : 0;
            const bool collapsed = collapsedGroups.contains(number);
            items.append({
                {"id", QStringLiteral("group:%1").arg(number)},
                {"kind", "group"},
                {"number", number},
                {"title", title},
                {"description", description},
                {"fileCount", int(paths.size())},
                {"viewedCount", viewedInGroup},
                {"collapsed", collapsed},
            });
            if (!collapsed) items.append(tree(shown, QStringLiteral("group%1").arg(number)));
        };
        for (int index = 0; index < groups.size(); index++) {
            const FileGroup &group = groups[index];
            const QSet<QString> paths(group.files.begin(), group.files.end());
            grouped.unite(paths);
            QList<PRFile> shown;
            for (const PRFile &file : visible) {
                if (paths.contains(file.path)) shown.append(file);
            }
            if (!shown.isEmpty()) section(index + 1, group.title, group.description, group.files, shown);
        }
        QList<PRFile> leftover;
        for (const PRFile &file : visible) {
            if (!grouped.contains(file.path)) leftover.append(file);
        }
        if (!leftover.isEmpty()) {
            QStringList paths;
            for (const PRFile &file : std::as_const(files)) {
                if (!grouped.contains(file.path)) paths.append(file.path);
            }
            section(int(groups.size()) + 1, Grouping::leftoverTitle, QStringLiteral("Files that changed after the groups were worked out."), paths, leftover);
        }
    } else {
        items = tree(visible, QString());
    }
    // A folder's guide line carries on below a row only if the next row is still inside that folder.
    for (int index = 0; index < items.size(); index++) {
        const bool last = index + 1 >= items.size() || items[index + 1].value("kind") == QLatin1String("group");
        items[index].insert("continuing", last ? 0 : items[index + 1].value("depth").toInt());
    }
    visibleFileCount = int(visible.size());
    rowModel.setItems(items);
    emit rowsChanged();
}

void PRStore::setOnlyOwned(bool value) {
    if (onlyOwnedFlag == value) return;
    onlyOwnedFlag = value;
    emit filtersChanged();
    scheduleRows();
    updateFind();
}

void PRStore::setSortByAttention(bool value) {
    if (sortByAttentionFlag == value) return;
    sortByAttentionFlag = value;
    emit filtersChanged();
    scheduleRows();
}

void PRStore::toggleCategory(QString name) {
    const auto category = Category::fromName(name);
    if (!category) return;
    if (!selectedCategories.remove(*category)) selectedCategories.insert(*category);
    emit filtersChanged();
    scheduleRows();
    updateFind();
}

void PRStore::clearCategories() {
    selectedCategories.clear();
    emit filtersChanged();
    scheduleRows();
    updateFind();
}

void PRStore::expandAll() {
    collapsedDirectories.clear();
    collapsedGroups.clear();
    const QStringList paths = pathsOf(files);
    expanded = QSet<QString>(paths.begin(), paths.end());
    scheduleRows();
}

void PRStore::collapseAll() {
    if (expanded.isEmpty()) return;
    const QStringList collapsed(expanded.cbegin(), expanded.cend());
    expanded.clear();
    scheduleRows();
    for (const QString &path : collapsed) emit fileCollapsed(path);
}

void PRStore::expandUnviewed() {
    const QSet<QString> wasExpanded = expanded;
    QSet<QString> unviewed;
    for (const PRFile &file : std::as_const(files)) {
        if (!viewed.contains(file.path)) unviewed.insert(file.path);
    }
    expanded = unviewed;
    // Open only the groups and folders that contain an unviewed file; leave the rest as they are.
    for (auto it = groupPaths.constBegin(); it != groupPaths.constEnd(); ++it) {
        const bool hasUnviewed = std::any_of(it->cbegin(), it->cend(), [&](const QString &path) { return unviewed.contains(path); });
        if (hasUnviewed) collapsedGroups.remove(it.key());
    }
    for (auto it = collapsedDirectories.begin(); it != collapsedDirectories.end();) {
        const QString key = *it;
        const int separator = key.indexOf(scopeSeparator);
        const QString scope = separator >= 0 ? key.left(separator) : QString();
        const QString folder = separator >= 0 ? key.mid(separator + 1) : key;
        QStringList candidates;
        if (scope.startsWith(QLatin1String("group"))) {
            candidates = groupPaths.value(scope.mid(5).toInt());
        } else {
            for (const PRFile &file : std::as_const(files)) candidates.append(file.path);
        }
        const QString prefix = folder + u'/';
        const bool hasUnviewed = std::any_of(candidates.cbegin(), candidates.cend(), [&](const QString &path) {
            return unviewed.contains(path) && path.startsWith(prefix);
        });
        if (hasUnviewed) it = collapsedDirectories.erase(it); else ++it;
    }
    scheduleRows();
    for (const QString &path : wasExpanded) {
        if (viewed.contains(path)) emit fileCollapsed(path);
    }
}

void PRStore::toggleExpanded(QString path) {
    const bool collapsed = expanded.remove(path);
    if (!collapsed) expanded.insert(path);
    scheduleRows();
    if (collapsed) emit fileCollapsed(path);
}

void PRStore::toggleDirectory(QString key) {
    if (!collapsedDirectories.remove(key)) collapsedDirectories.insert(key);
    scheduleRows();
}

void PRStore::showLargeDiff(QString path) {
    largeDiffsShown.insert(path);
    scheduleRows();
    emit displayChanged(path);
}

void PRStore::toggleViewed(QString path, bool announceCollapse) {
    if (!details) return;
    const bool nowViewed = !viewed.contains(path);
    bool collapsed = false;
    if (nowViewed) {
        viewed.insert(path);
        collapsed = expanded.remove(path);
    } else {
        viewed.remove(path);
    }
    emit viewedChanged();
    scheduleRows();
    if (collapsed && announceCollapse) emit fileCollapsed(path);
    setViewed(nowViewed, path, details->nodeID);
}

Task<void> PRStore::setViewed(bool nowViewed, QString path, QString pullRequestID) {
    QString failure;
    try {
        co_await GitHub::shared().setViewed(nowViewed, path, pullRequestID);
        co_return;
    } catch (const std::exception &error) {
        failure = describe(error);
    }
    // GitHub didn't take it, so the list goes back to what GitHub has.
    if (nowViewed) viewed.remove(path); else viewed.insert(path);
    emit viewedChanged();
    scheduleRows();
    setActionError(failure);
}

void PRStore::markTrivialViewed() {
    for (const PRFile &file : trivialUnviewed()) toggleViewed(file.path);
}

// MARK: Context, whitespace and whole files

PRFile PRStore::displayFile(const PRFile &file) {
    return prepared(file, revealed.value(textKey(file)), QStringLiteral("d"));
}

PRFile PRStore::wholeDisplayFile(const PRFile &file) {
    const auto text = fileTexts.constFind(textKey(file));
    if (text == fileTexts.constEnd() || text->lines.isEmpty()) return prepared(file, LineSet(), QStringLiteral("w0"));
    return prepared(file, LineSet(1, int(text->lines.size())), QStringLiteral("w"));
}

PRFile PRStore::prepared(const PRFile &file, const LineSet &lines, const QString &tag) {
    const bool hideWhitespace = Prefs::shared().hideWhitespace();
    const auto text = fileTexts.constFind(textKey(file));
    const bool hasText = text != fileTexts.constEnd();
    const QString key = QStringLiteral("%1|%2|%3|%4|%5").arg(tag, textKey(file)).arg(hideWhitespace).arg(hasText).arg(lines.key());
    if (const auto cached = displayCache.constFind(key); cached != displayCache.constEnd()) return *cached;
    const PRFile result = (hideWhitespace ? file.ignoringWhitespace() : file).revealing(lines, hasText ? &*text : nullptr);
    if (displayCache.size() > 400) displayCache.clear();
    displayCache.insert(key, result);
    return result;
}

Task<bool> PRStore::loadText(PRFile target) {
    const QString key = textKey(target);
    if (fileTexts.contains(key)) co_return true;
    // A removed file has no new version; everything there is to see is in its diff.
    if (target.status == QLatin1String("removed")) {
        fileTexts.insert(key, FileText(QString(), target.path));
        co_return true;
    }
    if (!details) co_return false;
    QString failure;
    try {
        const QString text = co_await GitHub::shared().fileText(ref, target.path, details->headSHA);
        fileTexts.insert(key, FileText(text, target.path));
        co_return true;
    } catch (const std::exception &error) {
        failure = describe(error);
    }
    setActionError(QStringLiteral("Couldn't load %1: %2").arg(target.path, failure));
    co_return false;
}

Task<void> PRStore::revealLines(PRFile target, int from, int through) {
    if (!co_await loadText(target)) co_return;
    const int count = int(fileTexts.value(textKey(target)).lines.size());
    const int last = through < 0 ? count : qMin(through, count);
    if (from <= last) revealed[textKey(target)].insert(from, last);
    emit displayChanged(target.path);
    updateFind();
}

void PRStore::reveal(QString path, int from, int through) {
    if (const PRFile *target = file(path)) revealLines(*target, from, through);
}

void PRStore::showWholeFile(QString path) {
    const PRFile *target = file(path);
    if (!target) return;
    wholeFile = path;
    emit wholeFileChanged();
    // Showing every line is revealing nothing new: the sheet asks for the whole file once its contents are here.
    revealLines(*target, 1, 0);
}

void PRStore::closeWholeFile() {
    wholeFile.clear();
    emit wholeFileChanged();
}

// MARK: Find in diff

std::optional<PRStore::FindMatch> PRStore::currentFind() const {
    if (findIndex < 0 || findIndex >= findMatches.size()) return std::nullopt;
    return findMatches[findIndex];
}

void PRStore::setFindQuery(const QString &query) {
    if (findQueryText == query) return;
    findQueryText = query;
    findIndex = 0;
    updateFind();
}

void PRStore::updateFind() {
    QList<FindMatch> matches;
    if (!findQueryText.isEmpty()) {
        for (const PRFile &file : visibleFiles()) {
            for (const DiffHunk &hunk : displayFile(file).hunks) {
                for (const DiffLine &line : hunk.lines) {
                    if (line.text.contains(findQueryText, Qt::CaseInsensitive)) matches.append({file.path, line.id()});
                }
            }
        }
    }
    findMatches = matches;
    if (findIndex >= matches.size()) findIndex = 0;
    emit findChanged();
}

void PRStore::beginFind() {
    if (!findVisible) {
        findVisible = true;
        emit findVisibleChanged();
    }
    emit findFocusRequested();
}

void PRStore::findStep(int delta) {
    if (!findVisible) {
        beginFind();
        return;
    }
    // Files, filters and revealed lines may have changed since the query was typed.
    updateFind();
    if (findMatches.isEmpty()) return;
    const int count = int(findMatches.size());
    findIndex = ((findIndex + delta) % count + count) % count;
    emit findChanged();
    showCurrentFind();
}

void PRStore::showCurrentFind() {
    const auto match = currentFind();
    if (!match) return;
    expanded.insert(match->path);
    largeDiffsShown.insert(match->path);
    QSet<QString> stillCollapsed;
    for (const QString &key : std::as_const(collapsedDirectories)) {
        const QString folder = key.section(scopeSeparator, -1) + u'/';
        if (!match->path.startsWith(folder)) stillCollapsed.insert(key);
    }
    collapsedDirectories = stillCollapsed;
    collapsedGroups.clear();
    // The list has to hold the match's file before anything can scroll to it.
    rowTimer.stop();
    rebuildRows();
    emit findScrollRequested(match->path, match->lineID);
}

void PRStore::closeFind() {
    findVisible = false;
    emit findVisibleChanged();
    setFindQuery(QString());
}

void PRStore::openThread(QString threadID) {
    if (!details) return;
    const ReviewThread *found = nullptr;
    for (const ReviewThread &thread : details->threads) {
        if (thread.id == threadID) found = &thread;
    }
    if (!found) return;
    const QString path = found->path;
    const PRFile *target = file(path);
    if (!target) return;

    // Open whatever filters, folders and groups could hide the file.
    if (onlyOwnedFlag && !ownedFiles.contains(path)) {
        onlyOwnedFlag = false;
        emit filtersChanged();
    }
    if (!selectedCategories.isEmpty()) {
        const auto analysis = analyses.constFind(path);
        if (analysis == analyses.constEnd() || !selectedCategories.contains(analysis->category)) {
            selectedCategories.clear();
            emit filtersChanged();
        }
    }
    expanded.insert(path);
    largeDiffsShown.insert(path);
    bool grouped = false;
    for (int index = 0; index < groups.size(); ++index) {
        if (!groups[index].files.contains(path)) continue;
        grouped = true;
        collapsedGroups.remove(index + 1);
    }
    if (!grouped) collapsedGroups.remove(int(groups.size()) + 1);
    for (auto it = collapsedDirectories.begin(); it != collapsedDirectories.end();) {
        const QString folder = it->section(scopeSeparator, -1) + u'/';
        if (path.startsWith(folder)) it = collapsedDirectories.erase(it); else ++it;
    }

    QString lineID;
    if (found->line > 0) {
        const PRFile shown = displayFile(*target);
        for (const DiffHunk &hunk : shown.hunks) {
            for (const DiffLine &line : hunk.lines) {
                const int number = found->side == DiffSide::Left ? line.oldLine : line.newLine;
                if (number == found->line) lineID = line.id();
            }
        }
    }
    rowTimer.stop();
    rebuildRows();
    lineTarget = QVariantMap{{"path", path}, {"lineID", lineID}, {"serial", ++lineTargetSerial}};
    emit lineTargetChanged();
}

void PRStore::clearLineTarget() {
    if (lineTarget.isEmpty()) return;
    lineTarget = {};
    emit lineTargetChanged();
}

// MARK: Ask Claude

void PRStore::ask(QString path, QString hunkLineID) {
    const PRFile *target = file(path);
    if (!target) return;
    const DiffHunk *hunk = nullptr;
    const PRFile shown = displayFile(*target);
    if (!hunkLineID.isEmpty()) {
        for (const DiffHunk &candidate : shown.hunks) {
            if (!candidate.lines.isEmpty() && candidate.lines.first().id() == hunkLineID) hunk = &candidate;
        }
    }
    const QString id = QStringLiteral("%1@%2#%3").arg(target->path, target->sha, hunk ? hunkLineID : QStringLiteral("file"));
    AskSession *session = askSessions.value(id);
    if (!session) {
        QString title = target->fileName();
        QString focus;
        if (hunk) {
            int first = 0, last = 0;
            for (const DiffLine &line : hunk->lines) {
                if (line.newLine <= 0) continue;
                if (first == 0) first = line.newLine;
                last = line.newLine;
            }
            if (first > 0) title += QStringLiteral(", lines %1–%2").arg(first).arg(last);
            focus = QStringLiteral("One part of the changes to %1:\n\n<diff>\n%2\n</diff>").arg(target->path, hunk->numberedText());
        } else {
            focus = QStringLiteral("The changes to %1 (%2, +%3 -%4):\n\n<diff>\n%5\n</diff>")
                        .arg(target->path, target->status).arg(target->additions).arg(target->deletions)
                        .arg(target->patchText().left(Ask::maxFocusChars));
        }
        session = new AskSession(this, title, focus);
        askSessions.insert(id, session);
    }
    asking = session;
    emit askingChanged();
}

void PRStore::closeAsk() {
    asking = nullptr;
    emit askingChanged();
}

// MARK: Comments and review

QList<DraftComment> PRStore::drafts(const LineKey &key) const {
    QList<DraftComment> result;
    for (const DraftComment &draft : draftComments) {
        if (draft.key == key) result.append(draft);
    }
    return result;
}

QVariantList PRStore::draftList() const {
    QVariantList list;
    for (const DraftComment &draft : draftComments) list.append(draftVariant(draft));
    return list;
}

QVariantList PRStore::threadsAt(QString key) const {
    QVariantList list;
    if (const auto decoded = LineKey::decode(key)) {
        for (const ReviewThread &thread : threadsByKey.value(*decoded)) list.append(thread.toVariant());
    }
    return list;
}

QVariantList PRStore::draftsAt(QString key) const {
    QVariantList list;
    if (const auto decoded = LineKey::decode(key)) {
        for (const DraftComment &draft : drafts(*decoded)) list.append(draftVariant(draft));
    }
    return list;
}

bool PRStore::hasAttachments(const LineKey &key) const {
    if (composing == key || threadsByKey.contains(key)) return true;
    for (const DraftComment &draft : draftComments) {
        if (draft.key == key) return true;
    }
    return false;
}

void PRStore::beginComposing(QString encoded, bool extend) {
    const auto key = LineKey::decode(encoded);
    if (!key) return;
    const PRFile *target = file(key->path);
    if (extend && composing && composing->path == key->path && target) {
        // GitHub takes a range only within one hunk of its own diff.
        for (const DiffHunk &hunk : target->hunks) {
            QList<LineKey> keys;
            for (const DiffLine &line : hunk.lines) {
                if (const auto anchor = line.anchor()) keys.append(LineKey{target->path, anchor->first, anchor->second});
            }
            const int marks[] = {int(keys.indexOf(composingStart ? *composingStart : *composing)), int(keys.indexOf(*composing)), int(keys.indexOf(*key))};
            if (marks[0] < 0 || marks[1] < 0 || marks[2] < 0) continue;
            const int low = std::min({marks[0], marks[1], marks[2]}), high = std::max({marks[0], marks[1], marks[2]});
            composing = keys[high];
            composingStart = low == high ? std::nullopt : std::optional<LineKey>(keys[low]);
            composingKeys.clear();
            for (int index = low; index <= high; index++) composingKeys.insert(keys[index]);
            emit composingChanged();
            return;
        }
    }
    composing = *key;
    composingStart.reset();
    composingKeys = {*key};
    emit composingChanged();
}

void PRStore::cancelComposing() {
    composing.reset();
    composingStart.reset();
    composingKeys.clear();
    composerText.clear();
    emit composerTextChanged();
    emit composingChanged();
}

void PRStore::addDraft() {
    const QString text = composerText.trimmed();
    if (!composing || text.isEmpty()) return;
    draftComments.append({QUuid::createUuid().toString(QUuid::WithoutBraces), *composing, composingStart, text});
    cancelComposing();
    emit draftsChanged();
    scheduleRows();
}

void PRStore::removeDraft(QString id) {
    draftComments.removeIf([&](const DraftComment &draft) { return draft.id == id; });
    emit draftsChanged();
    scheduleRows();
}

void PRStore::postComment(QJSValue done) { post(done); }

Task<void> PRStore::post(QJSValue done) {
    const QString text = composerText.trimmed();
    if (!details || !composing || text.isEmpty()) {
        finish(done, false);
        co_return;
    }
    const LineKey key = *composing;
    const std::optional<LineKey> start = composingStart;
    const PRDetails before = *details;
    const QString headSHA = before.headSHA;
    // The comment appears on its line at once, as a thread of its own, and the box closes.
    ReviewThread thread;
    thread.id = pendingID();
    thread.path = key.path;
    thread.line = key.line;
    thread.side = key.side;
    thread.startLine = start ? start->line : 0;
    thread.comments.append(ThreadComment{pendingID(), 0, viewer(), roughHtml(text), QDateTime::currentDateTimeUtc(), {}});
    change([&](PRDetails &next) { next.threads.append(thread); });
    cancelComposing();
    finish(done, true);

    QString failure;
    try {
        co_await GitHub::shared().addComment(ref, headSHA, key, start, text);
    } catch (const std::exception &error) {
        failure = describe(error);
    }
    if (!failure.isEmpty()) {
        setDetails(before);
        setActionError(keepingText(failure, text));
        co_return;
    }
    co_await reloadDetails();
}

void PRStore::submitReview(QString event, QString body, QJSValue done) { submit(event, body, done); }

Task<void> PRStore::submit(QString event, QString body, QJSValue done) {
    if (!details) {
        finish(done, false);
        co_return;
    }
    QString failure;
    try {
        co_await GitHub::shared().submitReview(ref, details->headSHA, event, body.trimmed(), draftComments);
    } catch (const std::exception &error) {
        failure = describe(error);
    }
    if (!failure.isEmpty()) {
        setActionError(failure);
        finish(done, false);
        co_return;
    }
    draftComments.clear();
    emit draftsChanged();
    // A review changes who still has to approve and whether the pull request can merge.
    auto status = loadMerge();
    auto reloaded = reloadDetails();
    co_await status;
    co_await reloaded;
    finish(done, true);
}

void PRStore::reply(QString threadID, QString body, QJSValue done) {
    if (!details) return;
    for (const ReviewThread &thread : details->threads) {
        if (thread.id == threadID && !thread.comments.isEmpty()) {
            const PRDetails before = *details;
            const qint64 first = thread.comments.first().databaseID;
            const ThreadComment written{pendingID(), 0, viewer(), roughHtml(body), QDateTime::currentDateTimeUtc(), {}};
            change([&](PRDetails &next) { applyReply(next, threadID, written); });
            finish(done, true);
            sendReply(first, body, before);
            return;
        }
    }
    finish(done, false);
}

Task<void> PRStore::sendReply(qint64 commentID, QString body, PRDetails before) {
    QString failure;
    try {
        co_await GitHub::shared().reply(ref, commentID, body);
    } catch (const std::exception &error) {
        failure = describe(error);
    }
    if (!failure.isEmpty()) {
        setDetails(before);
        setActionError(keepingText(failure, body));
        co_return;
    }
    co_await reloadDetails();
}

void PRStore::setResolved(QString threadID, bool resolved) {
    if (!details) return;
    const PRDetails before = *details;
    change([&](PRDetails &next) { applyResolved(next, threadID, resolved); });
    resolve(threadID, resolved, before);
}

Task<void> PRStore::resolve(QString threadID, bool resolved, PRDetails before) {
    QString failure;
    try {
        co_await GitHub::shared().setResolved(resolved, threadID);
    } catch (const std::exception &error) {
        failure = describe(error);
    }
    if (!failure.isEmpty()) {
        setDetails(before);
        setActionError(failure);
        co_return;
    }
    co_await reloadDetails();
}

void PRStore::renderMarkdown(QString text, QJSValue done) { render(text, done); }

Task<void> PRStore::render(QString text, QJSValue done) {
    QString html;
    try {
        html = co_await GitHub::shared().renderMarkdown(text, ref.repoPath());
    } catch (const std::exception &error) {
        setActionError(describe(error));
    }
    if (done.isCallable()) done.call({QJSValue(html)});
}
