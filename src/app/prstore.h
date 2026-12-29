#pragma once

#include "diff.h"
#include "listmodel.h"
#include "models.h"
#include "task.h"

#include <QJSValue>

#include <functional>
#include <QObject>
#include <QPointF>
#include <QTimer>

class AskSession;

/// Everything about one open pull request: details, files, viewed set, analyses, draft comments, and
/// view state (expanded files, filters, sort). Also builds the flattened file tree the Files tab shows.
class GitHub;

class PRStore : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString refId READ refId CONSTANT)
    Q_PROPERTY(QString repoPath READ repoPath CONSTANT)
    Q_PROPERTY(int number READ number CONSTANT)
    /// "loading", "loaded" or "failed".
    Q_PROPERTY(QString loadState MEMBER loadState NOTIFY loadStateChanged)
    Q_PROPERTY(QString loadError MEMBER loadError NOTIFY loadStateChanged)
    /// Being fetched from GitHub. What is on screen meanwhile is from the last fetch, or from last time the app ran.
    Q_PROPERTY(bool refreshing READ refreshing NOTIFY refreshingChanged)
    Q_PROPERTY(QVariantMap details MEMBER detailsMap NOTIFY detailsChanged)
    /// Comments, reviews, commits and events in the order GitHub shows them.
    Q_PROPERTY(VariantListModel *timeline READ timeline CONSTANT)
    /// Merge status; empty until loaded, or if it couldn't be read.
    Q_PROPERTY(QVariantMap mergeInfo MEMBER mergeInfo NOTIFY mergeInfoChanged)
    /// "full", "mine", "none", or empty until worked out.
    Q_PROPERTY(QString approval MEMBER approval NOTIFY approvalChanged)
    Q_PROPERTY(QString actionError MEMBER actionError NOTIFY actionErrorChanged)
    /// "idle", "working", "failed" or "done", with a message for the middle two.
    Q_PROPERTY(QString analysisState MEMBER analysisState NOTIFY analysisChanged)
    Q_PROPERTY(QString analysisMessage MEMBER analysisMessage NOTIFY analysisChanged)
    Q_PROPERTY(QString groupingState MEMBER groupingState NOTIFY groupingChanged)
    Q_PROPERTY(QString groupingMessage MEMBER groupingMessage NOTIFY groupingChanged)
    Q_PROPERTY(bool hasGroups READ hasGroups NOTIFY rowsChanged)
    /// How many logical changes the files have been sorted into; fewer than two means there is nothing to group by.
    Q_PROPERTY(int groupCount READ groupCount NOTIFY rowsChanged)

    /// The file list: group headings, folders and files, in display order.
    Q_PROPERTY(VariantListModel *rows READ rows CONSTANT)
    Q_PROPERTY(int fileCount READ fileCount NOTIFY filesChanged)
    Q_PROPERTY(int visibleFileCount MEMBER visibleFileCount NOTIFY rowsChanged)
    Q_PROPERTY(int viewedCount READ viewedCount NOTIFY viewedChanged)
    Q_PROPERTY(int trivialUnviewedCount READ trivialUnviewedCount NOTIFY rowsChanged)
    /// How many files the AI put in each category, by category name.
    Q_PROPERTY(QVariantMap categoryCounts READ categoryCounts NOTIFY rowsChanged)
    Q_PROPERTY(QStringList selectedCategories READ selectedCategoryNames NOTIFY filtersChanged)
    Q_PROPERTY(bool onlyOwned READ onlyOwned WRITE setOnlyOwned NOTIFY filtersChanged)
    Q_PROPERTY(int ownedCount READ ownedCount NOTIFY ownersChanged)
    Q_PROPERTY(bool sortByAttention READ sortByAttention WRITE setSortByAttention NOTIFY filtersChanged)
    /// Code owners whose approval is still needed. `ownersKnown` is false until loaded, or with no CODEOWNERS.
    Q_PROPERTY(QStringList outstandingOwners MEMBER outstandingOwnerList NOTIFY ownersChanged)
    Q_PROPERTY(bool ownersKnown MEMBER ownersKnown NOTIFY ownersChanged)

    // Comments
    /// The line the comment being written is attached to (an encoded LineKey), or empty.
    Q_PROPERTY(QString composing READ composingKey NOTIFY composingChanged)
    Q_PROPERTY(QString composingLabel READ composingLabel NOTIFY composingChanged)
    /// The comment being written covers more than one line.
    Q_PROPERTY(bool composingIsRange READ composingIsRange NOTIFY composingChanged)
    Q_PROPERTY(QString composerText MEMBER composerText NOTIFY composerTextChanged)
    Q_PROPERTY(QVariantList drafts READ draftList NOTIFY draftsChanged)
    /// Bumped whenever review threads change, for views that look them up by line.
    Q_PROPERTY(int threadsRevision MEMBER threadsRevision NOTIFY threadsChanged)

    // Find in diff
    Q_PROPERTY(bool findVisible MEMBER findVisible NOTIFY findVisibleChanged)
    Q_PROPERTY(QString findQuery READ findQuery WRITE setFindQuery NOTIFY findChanged)
    Q_PROPERTY(int findCount READ findCount NOTIFY findChanged)
    Q_PROPERTY(int findIndex MEMBER findIndex NOTIFY findChanged)

    Q_PROPERTY(AskSession *asking MEMBER asking NOTIFY askingChanged)
    /// Path of the file shown whole in a sheet, or empty.
    Q_PROPERTY(QString wholeFile MEMBER wholeFile NOTIFY wholeFileChanged)
    Q_PROPERTY(int notesRevision MEMBER notesRevision NOTIFY notesChanged)
    /// A line the Files tab should scroll to: `{path, lineID, serial}`, or empty.
    Q_PROPERTY(QVariantMap lineTarget MEMBER lineTarget NOTIFY lineTargetChanged)

public:
    explicit PRStore(PRRef ref, QObject *parent = nullptr);

    const PRRef ref;
    std::optional<PRDetails> details;
    QList<PRFile> files;

    QString refId() const { return ref.id(); }
    QString repoPath() const { return ref.repoPath(); }
    int number() const { return ref.number; }
    VariantListModel *rows() { return &rowModel; }
    VariantListModel *timeline() { return &timelineModel; }
    bool composingIsRange() const { return composingStart.has_value(); }
    int fileCount() const { return int(files.size()); }
    int viewedCount() const;
    int trivialUnviewedCount() const { return int(trivialUnviewed().size()); }
    QVariantMap categoryCounts() const;
    QStringList selectedCategoryNames() const;
    bool hasGroups() const { return groupsShown; }
    int groupCount() const { return int(groups.size()); }
    bool onlyOwned() const { return onlyOwnedFlag; }
    void setOnlyOwned(bool value);
    int ownedCount() const { return int(ownedFiles.size()); }
    bool sortByAttention() const { return sortByAttentionFlag; }
    void setSortByAttention(bool value);
    QString composingKey() const { return composing ? composing->encoded() : QString(); }
    QString composingLabel() const { return composing ? LineKey::label(composingStart, *composing) : QString(); }
    QVariantList draftList() const;
    QString findQuery() const { return findQueryText; }
    void setFindQuery(const QString &query);
    int findCount() const { return int(findMatches.size()); }

    // Loading
    Q_INVOKABLE void loadIfNeeded();
    bool refreshing() const { return refreshes > 0; }
    Q_INVOKABLE void reload();
    /// Refreshes a PR that is already showing. One that hasn't loaded yet, or failed to, is left alone.
    void reloadIfLoaded();
    Q_INVOKABLE void clearActionError();

    // Merging and conversation. Each calls `done(ok)` when it has finished and the PR has been reloaded.
    Q_INVOKABLE void edit(QVariantMap meta, QString body, QJSValue done = {});
    Q_INVOKABLE void remove(QVariantMap meta, QJSValue done = {});
    /// Adds the viewer's reaction, or takes it away if they had already given it.
    Q_INVOKABLE void toggleReaction(QString content, QVariantMap meta);
    Q_INVOKABLE void merge(QString method, QString headline, QString body, bool automatic, QJSValue done = {});
    Q_INVOKABLE void disableAutoMerge(QJSValue done = {});
    Q_INVOKABLE void enqueue(QJSValue done = {});
    Q_INVOKABLE void dequeue(QJSValue done = {});
    Q_INVOKABLE void updateBranch(QJSValue done = {});
    Q_INVOKABLE void markReady(QJSValue done = {});
    /// Posts a comment to the conversation if there is one; `setOpen` of 1 reopens the PR after, 0 closes it, -1 does neither.
    Q_INVOKABLE void comment(QString body, int setOpen = -1, QJSValue done = {});

    // Analysis
    /// Analyses files that are new or changed since the last analysis; with `force`, starts over for every file.
    Q_INVOKABLE void startAnalysis(bool force = false);
    Q_INVOKABLE void startGrouping(bool force = false);
    bool isStale(const PRFile &file) const;
    /// The AI's notes for a file, by the diff line each is pinned to. Hidden while the file awaits
    /// re-analysis, since its line numbers may have moved.
    QHash<int, QList<FileNote>> notePins(const PRFile &file) const;

    // Files
    Q_INVOKABLE void toggleCategory(QString name);
    Q_INVOKABLE void clearCategories();
    Q_INVOKABLE void expandAll();
    Q_INVOKABLE void collapseAll();
    Q_INVOKABLE void expandUnviewed();
    Q_INVOKABLE void toggleExpanded(QString path);
    Q_INVOKABLE void toggleDirectory(QString key);
    Q_INVOKABLE void toggleGroup(int number);
    Q_INVOKABLE void expandGroups();
    Q_INVOKABLE void collapseGroups();
    /// Opens the groups that still have a file to look at and closes the rest.
    Q_INVOKABLE void expandUnviewedGroups();
    Q_INVOKABLE void toggleViewed(QString path, bool announceCollapse = true);
    /// Marks every file of a group as viewed, or if they all are already, as not viewed.
    Q_INVOKABLE void toggleGroupViewed(int number);
    Q_INVOKABLE void markTrivialViewed();
    Q_INVOKABLE void showLargeDiff(QString path);
    bool largeDiffShown(const QString &path) const { return largeDiffsShown.contains(path); }
    const PRFile *file(const QString &path) const;

    // Context, whitespace and whole files
    /// The file as the diff list shows it: whitespace-only changes hidden if asked, and any revealed context added.
    PRFile displayFile(const PRFile &file);
    /// The file with every line of it shown. Until its contents have loaded this is just the diff.
    PRFile wholeDisplayFile(const PRFile &file);
    /// Shows lines the diff leaves out, numbered as in the new version. `through` of -1 means to the end of the file.
    Q_INVOKABLE void reveal(QString path, int from, int through);
    Q_INVOKABLE void showWholeFile(QString path);
    Q_INVOKABLE void closeWholeFile();
    QString wholeFilePath() const { return wholeFile; }

    // Find in diff
    struct FindMatch {
        QString path;
        /// `DiffLine::id` of the matching line.
        QString lineID;
        bool operator==(const FindMatch &) const = default;
    };
    std::optional<FindMatch> currentFind() const;
    Q_INVOKABLE void beginFind();
    /// Moves to the next or previous matching line, opening whatever hides it, and scrolls to it.
    Q_INVOKABLE void findStep(int delta);
    Q_INVOKABLE void closeFind();
    /// Opens a review thread's file at its line in the Files changed tab.
    Q_INVOKABLE void openThread(QString threadID);
    /// The Files tab has reached `lineTarget`.
    Q_INVOKABLE void clearLineTarget();

    // Ask Claude
    /// Opens a conversation with Claude about a file, or about the hunk of it that starts with the given line.
    Q_INVOKABLE void ask(QString path, QString hunkLineID = {});
    Q_INVOKABLE void closeAsk();

    /// Somewhere for views to leave small things they want back if they are rebuilt: a half-written
    /// reply, whether a thread was folded away.
    Q_INVOKABLE QVariant scratch(QString key) const { return scratchValues.value(key); }
    Q_INVOKABLE void setScratch(QString key, QVariant value) { scratchValues.insert(key, value); }

    // Sticky notes
    /// How far a note has been dragged from the line it is pinned to.
    /// Where the reader has put a sticky note, as the note describes it; empty for one never moved.
    Q_INVOKABLE QVariantMap noteAnchor(QString id) const { return noteAnchors.value(id); }
    Q_INVOKABLE void setNoteAnchor(QString id, QVariantMap anchor) { noteAnchors.insert(id, anchor); }

    // Comments and review
    QList<ReviewThread> threads(const LineKey &key) const { return threadsByKey.value(key); }
    QList<DraftComment> drafts(const LineKey &key) const;
    Q_INVOKABLE QVariantList threadsAt(QString key) const;
    Q_INVOKABLE QVariantList draftsAt(QString key) const;
    bool hasAttachments(const LineKey &key) const;
    /// Whether a line is part of the range a multi-line comment is being written on.
    bool inComposingRange(const LineKey &key) const { return composingStart && composingKeys.contains(key); }
    /// Starts a comment on a line. With `extend`, and a comment already being written in the same hunk,
    /// the comment grows to cover every line from there to here instead.
    Q_INVOKABLE void beginComposing(QString key, bool extend = false);
    Q_INVOKABLE void cancelComposing();
    /// Keeps the comment being written as a pending review comment.
    Q_INVOKABLE void addDraft();
    /// Posts a comment on a line immediately, without starting or adding to a review.
    Q_INVOKABLE void postComment(QJSValue done = {});
    Q_INVOKABLE void removeDraft(QString id);
    Q_INVOKABLE void submitReview(QString event, QString body, QJSValue done = {});
    Q_INVOKABLE void reply(QString threadID, QString body, QJSValue done = {});
    Q_INVOKABLE void setResolved(QString threadID, bool resolved);
    /// Markdown as GitHub would render it in this repository; `done(html)` gets the result, empty on failure.
    Q_INVOKABLE void renderMarkdown(QString text, QJSValue done);

signals:
    void loadStateChanged();
    void refreshingChanged();
    void detailsChanged();
    void mergeInfoChanged();
    void approvalChanged();
    void actionErrorChanged();
    void analysisChanged();
    void groupingChanged();
    void filesChanged();
    void rowsChanged();
    void viewedChanged();
    void filtersChanged();
    void ownersChanged();
    void composingChanged();
    void composerTextChanged();
    void draftsChanged();
    void threadsChanged();
    void findVisibleChanged();
    void findChanged();
    /// Asks the find field to take the keyboard focus.
    void findFocusRequested();
    /// Asks the diff list to scroll to the current match.
    void findScrollRequested(QString path, QString lineID);
    void lineTargetChanged();
    void askingChanged();
    void wholeFileChanged();
    void notesChanged();
    /// What a file's diff shows has changed: context revealed, contents loaded, whitespace setting.
    void displayChanged(QString path);
    /// A file that was expanded has just been collapsed, so its row is kept in view.
    void fileCollapsed(QString path);
    /// A group that was expanded has just been collapsed, so its heading is kept in view.
    void groupCollapsed(int number);
    /// The viewer just merged this pull request directly (not through auto-merge or the merge queue).
    void mergedByViewer();

private:
    Task<void> load();
    /// Loads the pull request from the given client and shows it. Returns what went wrong, or nothing.
    Task<QString> show(GitHub *github);
    Task<void> loadOwners(GitHub *github, PRDetails details, QStringList paths);
    Task<void> reloadDetails();
    Task<void> loadApproval(GitHub *github = nullptr);
    Task<void> loadMerge();
    Task<void> pollMerge(CancelToken cancel);
    Task<void> applyDebugDiffOptions();
    void setDetails(const PRDetails &details);
    void setActionError(const QString &message);

    enum class Action { Edit, Remove, React, Merge, DisableAutoMerge, Enqueue, Dequeue, UpdateBranch, MarkReady, Comment };
    struct ActionArgs {
        QVariantMap meta;
        QString text, headline, body, method;
        bool flag = false;
        int setOpen = -1;
    };
    /// Runs an action on the PR, then reloads it, and tells `done` whether the action succeeded.
    Task<void> act(Action action, ActionArgs args, bool reloadMerge, QJSValue done);

    void restoreAnalysis();
    void runAnalysis();
    Task<void> analyse(QList<PRFile> targets, QList<PRFile> allFiles, PRDetails details, QString model, CancelToken cancel);
    void saveAnalysis();
    void setAnalysisStatus(const QString &state, const QString &message = {});
    QList<PRFile> filesNeedingAnalysis() const;
    void restoreGroups();
    Task<void> group(QList<PRFile> files, QHash<QString, FileAnalysis> analyses, PRDetails details, QString signature,
                     QString model, CancelToken cancel);
    void setGroupingStatus(const QString &state, const QString &message = {});

    QString emphasis(const PRFile &file) const;
    int rank(const PRFile &file) const;
    QList<PRFile> visibleFiles() const;
    QList<PRFile> trivialUnviewed() const;
    QList<QVariantMap> tree(const QList<PRFile> &files, const QString &scope) const;
    QVariantMap fileRow(const PRFile &file, int depth) const;
    /// Rebuilds the file list soon; several changes in a row make one rebuild.
    void scheduleRows() { rowTimer.start(); }
    void rebuildRows();

    QString textKey(const PRFile &file) const { return file.path + u'@' + file.sha; }
    PRFile prepared(const PRFile &file, const LineSet &revealed, const QString &tag);
    /// Fetches the new version of a file, if it isn't already here. Returns whether it is available.
    Task<bool> loadText(PRFile file);
    Task<void> revealLines(PRFile file, int from, int through);
    Task<void> setViewed(bool viewed, QString path, QString pullRequestID);
    void updateFind();
    void showCurrentFind();
    Task<void> post(QJSValue done);
    Task<void> submit(QString event, QString body, QJSValue done);
    Task<void> sendReply(qint64 commentID, QString body, PRDetails before);
    Task<void> resolve(QString threadID, bool resolved, PRDetails before);
    /// Redraws the pull request with a change made to it, ahead of GitHub confirming the change.
    void change(const std::function<void(PRDetails &)> &apply);
    /// The viewer as an author, for what they have just written.
    User viewer() const;
    /// A failure message for something written that didn't go through, having saved the text to the clipboard.
    QString keepingText(const QString &failure, const QString &text) const;
    Task<void> render(QString text, QJSValue done);

    VariantListModel rowModel;
    VariantListModel timelineModel;
    QVariantHash scratchValues;
    QTimer rowTimer;
    QString loadState = QStringLiteral("loading");
    QString loadError;
    QVariantMap detailsMap;
    QVariantMap mergeInfo;
    CancelToken mergePoll;
    QString approval;
    QString actionError;
    bool started = false;
    /// How many fetches from GitHub are under way.
    int refreshes = 0;
    /// Set while what is shown comes from disk and not from GitHub: nothing is started on the strength of it.
    bool stale = false;

    QSet<QString> viewed;
    QHash<QString, FileAnalysis> analyses;
    QString analysisState = QStringLiteral("idle");
    QString analysisMessage;
    /// Head commit the stored analysis was made at.
    QString analysedHead;
    /// Blob SHA each file had when it was analysed.
    QHash<QString, QString> analysedSHAs;
    bool analysing = false;
    QString analysingHead;
    CancelToken analysisCancel;

    /// The PR's files sorted into logical changes, in reading order. Empty until worked out, or if there is
    /// only one change. May be from an earlier version of the PR while newer ones are being worked out.
    QList<FileGroup> groups;
    QString groupingState = QStringLiteral("idle");
    QString groupingMessage;
    bool grouping = false;
    /// The file versions the grouping in progress is for.
    QString groupingSignature;
    CancelToken groupingCancel;
    bool groupsShown = false;
    /// Every file of each group shown, by group number, whatever the filters.
    QHash<int, QStringList> groupPaths;

    // View state
    QSet<QString> expanded;
    QSet<QString> collapsedDirectories;
    /// Groups folded away, by their number.
    QSet<int> collapsedGroups;
    QSet<QString> largeDiffsShown;
    /// Categories to show; empty shows every category.
    QSet<FileCategory> selectedCategories;
    bool onlyOwnedFlag = false;
    bool sortByAttentionFlag = false;
    int visibleFileCount = 0;
    /// Files the viewer is a code owner of, with the CODEOWNERS entry that matched.
    QHash<QString, QString> ownedFiles;
    QStringList outstandingOwnerList;
    bool ownersKnown = false;

    // Context and whole-file display
    /// New-version contents of files, by path and blob SHA.
    QHash<QString, FileText> fileTexts;
    /// Lines revealed beyond GitHub's diff, by path and blob SHA, numbered as in the new version.
    QHash<QString, LineSet> revealed;
    QHash<QString, PRFile> displayCache;
    QString wholeFile;

    // Find
    bool findVisible = false;
    QString findQueryText;
    QList<FindMatch> findMatches;
    int findIndex = 0;
    QVariantMap lineTarget;
    int lineTargetSerial = 0;

    AskSession *asking = nullptr;
    QHash<QString, AskSession *> askSessions;
    QHash<QString, QVariantMap> noteAnchors;
    int notesRevision = 0;

    // Comments
    std::optional<LineKey> composing;
    /// First line of the range being commented on, when it is more than one line.
    std::optional<LineKey> composingStart;
    /// Every line in the range being commented on.
    QSet<LineKey> composingKeys;
    /// Text of the comment being written. Kept here so it survives the composer moving to another line.
    QString composerText;
    QList<DraftComment> draftComments;
    QHash<LineKey, QList<ReviewThread>> threadsByKey;
    int threadsRevision = 0;
};
