#pragma once

#include <QDateTime>
#include <QHash>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVariantMap>

#include <optional>

struct PRRef {
    QString owner;
    QString repo;
    int number = 0;

    QString id() const { return QStringLiteral("%1/%2#%3").arg(owner, repo).arg(number); }
    QString repoPath() const { return owner + u'/' + repo; }
    bool operator==(const PRRef &) const = default;

    /// Accepts a PR URL, `owner/repo#123`, or `owner/repo/123`.
    static std::optional<PRRef> parse(const QString &input);
    /// Whether the owner, repo and number are safe to use as path components and API path parts.
    bool valid() const;
};

inline size_t qHash(const PRRef &ref, size_t seed = 0) { return qHashMulti(seed, ref.owner, ref.repo, ref.number); }

/// How much of the reviewer's attention a file needs. Declared in order of attention, most first.
enum class FileCategory { Risky, Important, Routine, Trivial };

namespace Category {
inline constexpr FileCategory all[] = {FileCategory::Risky, FileCategory::Important, FileCategory::Routine, FileCategory::Trivial};
/// The name used in stored analyses and in the AI's answers: "risky", "important"…
QString name(FileCategory category);
std::optional<FileCategory> fromName(const QString &name);
QString label(FileCategory category);
QString help(FileCategory category);
/// Lower sorts first when ordering by attention.
inline int rank(FileCategory category) { return int(category); }
}

/// A point of interest the AI picked out, on lines of the new version of the file.
struct FileNote {
    int startLine = 0;
    int endLine = 0;
    QString text;

    QString lineLabel() const;
    bool operator==(const FileNote &) const = default;
};

struct FileAnalysis {
    FileCategory category = FileCategory::Routine;
    QString summary;
    /// Specific places in the file the reviewer should look at. Usually empty.
    QList<FileNote> notes;
};

enum class DiffSide { Left, Right };

inline QString sideName(DiffSide side) { return side == DiffSide::Left ? QStringLiteral("LEFT") : QStringLiteral("RIGHT"); }

struct LineKey {
    QString path;
    DiffSide side = DiffSide::Right;
    int line = 0;

    bool operator==(const LineKey &) const = default;
    /// A text form that survives a trip through QML: `path|L|12`.
    QString encoded() const;
    static std::optional<LineKey> decode(const QString &text);
    static QString label(const std::optional<LineKey> &start, const LineKey &end);
};

inline size_t qHash(const LineKey &key, size_t seed = 0) { return qHashMulti(seed, key.path, int(key.side), key.line); }

struct DiffLine {
    enum Kind { Context, Addition, Deletion };

    Kind kind = Context;
    /// Line numbers start at 1; 0 means the line doesn't exist on that side.
    int oldLine = 0;
    int newLine = 0;
    QString text;
    /// Whether the line begins inside a block comment opened on an earlier line of the hunk.
    bool startsInBlockComment = false;
    /// Ranges (start, length) that differ from the line this one replaced or was replaced by.
    QList<QPair<int, int>> changed;
    /// Context revealed from the file's contents. It isn't part of GitHub's diff, so it can't take comments.
    bool isExtra = false;

    /// Identifies the line within its file.
    QString id() const { return QString::number(oldLine) + u':' + QString::number(newLine); }

    /// The side and line number GitHub uses to anchor a review comment on this line.
    std::optional<QPair<DiffSide, int>> anchor() const;
};

struct DiffHunk {
    QString header;
    QList<DiffLine> lines;
    /// Lines hidden directly above this hunk (first, last), numbered as in the new version of the file.
    /// Set only on a file prepared for display.
    std::optional<QPair<int, int>> gapAbove;

    /// The hunk as given to the AI: each line carries its new-file line number so it can cite lines.
    QString numberedText() const;
};

/// The part of a file below its last hunk that isn't shown.
struct DiffTail {
    /// First hidden line, numbered as in the new version of the file.
    int from = 0;
    /// Last line of the file, or nothing while the file's contents haven't been fetched.
    std::optional<int> through;

    bool operator==(const DiffTail &) const = default;
};

/// One row of the side-by-side view: an old line paired with a new line. Either may be missing.
struct SplitPair {
    std::optional<DiffLine> left;
    std::optional<DiffLine> right;
};

class LineSet;
struct FileText;

struct PRFile {
    QString path;
    /// Empty unless the file was renamed or copied.
    QString previousPath;
    QString status;
    int additions = 0;
    int deletions = 0;
    /// Blob SHA of the file at the PR head; used to key cached analysis.
    QString sha;
    QList<DiffHunk> hunks;
    bool hasPatch = false;
    /// Lines of the file hidden below the last hunk. Set only on a file prepared for display.
    std::optional<DiffTail> tail;

    int lineCount() const;
    QString fileName() const { return path.section(u'/', -1); }

    /// Heuristic: test code, fixtures and snapshots.
    bool isTest() const;

    /// The diff as given to the AI: each line carries its new-file line number so notes can cite lines.
    QString patchText() const;

    /// Where each note sits in the diff: the new-file line number of the row it is pinned to.
    /// A note whose lines aren't in the diff is pinned to the nearest line that is.
    QHash<int, QList<FileNote>> notePins(const QList<FileNote> &notes) const;

    /// The file with lines that differ only in whitespace shown as unchanged, and hunks left with no
    /// changes dropped. A line is matched with its replacement inside one run of removals and additions.
    PRFile ignoringWhitespace() const;

    /// The file prepared for display: `revealed` lines (numbered as in the new version) that the diff
    /// leaves out are added as context, hunks that now touch are joined, and each hunk records the lines
    /// still hidden above it. `text` is the new version of the file; without it nothing can be revealed
    /// and what lies below the last hunk is unknown.
    PRFile revealing(const LineSet &revealed, const FileText *text) const;
};

/// Pairs the lines of a hunk for the side-by-side view. Within a run of changes, deletions are paired
/// with additions in order.
QList<SplitPair> splitPairs(const DiffHunk &hunk);

struct User {
    QString login;
    QString avatarUrl;

    bool isNull() const { return login.isEmpty(); }
    QVariantMap toVariant() const;
};

struct Reviewer {
    enum State { Approved, ChangesRequested, Commented, Dismissed, Pending };

    /// A person, or a team (shown by name, without an avatar).
    User user;
    State state = Commented;
    /// Asked to review as a code owner, and yet to review.
    bool asCodeOwner = false;
    /// How CODEOWNERS would name this reviewer: `@login` or `@org/team-slug`, lower-cased.
    QString ownerHandle;

    QVariantMap toVariant() const;
};

struct ThreadComment {
    QString id;
    qint64 databaseID = 0;
    User author;
    QString bodyHTML;
    QDateTime date;
    QVariantMap meta;
};

struct ReviewThread {
    QString id;
    bool isResolved = false;
    bool isOutdated = false;
    QString path;
    /// 0 when the thread's line is no longer in the diff.
    int line = 0;
    DiffSide side = DiffSide::Right;
    /// First line of the range, when the thread is about more than one line; otherwise 0.
    int startLine = 0;
    /// The diff hunk the thread was started on, ending at the commented line.
    QString diffHunk;
    QList<ThreadComment> comments;

    std::optional<LineKey> key() const;
    QVariantMap toVariant() const;
};

struct PRDetails {
    QString nodeID;
    PRRef ref;
    QString title;
    QString body;
    /// The description as rendered by GitHub.
    QString bodyHTML;
    /// What the viewer may do with the description: edit it, react to it.
    QVariantMap descriptionMeta;
    QString state;
    bool isDraft = false;
    /// Waiting in the base branch's merge queue.
    bool isInMergeQueue = false;
    /// Whether GitHub says the viewer was the one who merged this pull request.
    bool mergedByViewer = false;
    QString url;
    User author;
    QDateTime createdAt;
    QString baseRefName;
    QString headRefName;
    QString headSHA;
    int additions = 0;
    int deletions = 0;
    /// Empty when GitHub gives no decision.
    QString reviewDecision;
    QString viewerLogin;
    /// Comments, reviews, commits and events in the order GitHub shows them, ready for display.
    QVariantList timeline;
    QList<ReviewThread> threads;
    /// The stack this PR belongs to, if any; otherwise empty.
    QVariantMap stack;
    QList<Reviewer> reviewers;
    /// Sorted for display: what needs attention first, skipped checks last.
    QVariantList checks;

    QStringList reviewerLogins(Reviewer::State state) const;
};

struct DraftComment {
    QString id;
    /// The line the comment is attached to: the last line of its range.
    LineKey key;
    /// First line of the range, for a comment on more than one line.
    std::optional<LineKey> start;
    QString body;

    QString lineLabel() const { return LineKey::label(start, key); }
};

enum class Approval {
    /// Has every approval it needs.
    Full,
    /// The viewer has approved, but more approval is needed.
    Mine,
    None,
};

struct InboxItem {
    PRRef ref;
    QString title;
    QString author;
    QString avatarUrl;
    bool isDraft = false;
    QDateTime updatedAt;
    int additions = 0;
    int deletions = 0;
    int changedFiles = 0;
    /// Position and size of the PR's stack; 0 if it isn't in one.
    int stackPosition = 0;
    int stackSize = 0;
    /// OPEN, MERGED or CLOSED. Rows from the inbox searches are always open; pinned and recent ones may not be.
    QString state = QStringLiteral("OPEN");
    /// Waiting in the base branch's merge queue.
    bool isInMergeQueue = false;
    /// Whether GitHub says the viewer was the one who merged this pull request.
    bool mergedByViewer = false;
    /// When the viewer's latest review approved the PR, if it did. Used to keep approved PRs out of Active
    /// until there is newer activity involving the viewer.
    QDateTime viewerApprovedAt;
    Approval approval = Approval::None;
};

/// A set of files that make up one logical part of a pull request.
struct FileGroup {
    /// A short heading.
    QString title;
    /// A sentence or two on what this part of the change does.
    QString description;
    QStringList files;

    bool operator==(const FileGroup &) const = default;
};

/// "3 hours ago", "yesterday", "in 2 minutes".
QString relativeTime(const QDateTime &date, const QDateTime &now = QDateTime::currentDateTimeUtc());
