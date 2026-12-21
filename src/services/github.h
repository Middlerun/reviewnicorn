#pragma once

#include "codeowners.h"
#include "models.h"
#include "task.h"

#include <QJsonObject>
#include <QJsonValue>
#include <QNetworkAccessManager>

/// The only GitHub client. GraphQL for PR details, timeline, search, viewed state and thread resolution;
/// REST for the file list with patches, CODEOWNERS contents, teams, comments and review submission.
///
/// With REVIEWNICORN_MOCK set to a fixture file, nothing goes over the network: answers come from the
/// fixture and changes are accepted and dropped. That is for checking the interface without an account.
///
/// Answers to requests that only read are kept on disk, under `github` in the data folder. `cached()` is a
/// second client that answers from there alone and fails on anything not kept, so a pull request can be
/// shown as it was last time while `shared()` fetches it again (stale-while-revalidate).
class GitHub {
public:
    static GitHub &shared();
    /// Answers only from what `shared()` has kept on disk; a request that isn't there throws.
    static GitHub &cached();

    // Inbox
    Task<QList<InboxItem>> search(QString query);
    struct Lookup {
        InboxItem item;
        bool isOpen = false;
    };
    /// One pull request as a sidebar row, and whether it is still open.
    Task<std::optional<Lookup>> inboxItem(PRRef ref);
    Task<QString> viewerLogin();
    /// When the viewer last took part in a PR's discussion or was last addressed in it: their own comments
    /// and reviews, comments that mention them, and replies in review threads they have commented in.
    Task<std::optional<QDateTime>> lastInvolvement(PRRef ref, QString viewer);

    /// Whether a PR has all the approval it needs, or failing that whether the viewer has approved it.
    /// GitHub's own review decision is used when it gives one. It gives none when the requirements come
    /// from rulesets instead of classic branch protection, so those are worked out here: enough approvals,
    /// nobody requesting changes and, where code owners must approve, an approval for every owned file.
    /// `approvers` and `objectors` are the authors of the latest approving and change-requesting reviews.
    /// `paths` are the PR's files, or nothing when they aren't all known, which leaves code-owner approval unjudged.
    Task<Approval> approval(PRRef ref, QString baseBranch, QString reviewDecision, QStringList approvers, QStringList objectors,
                            std::optional<QStringList> paths, QString viewer);

    // Pull request
    Task<PRDetails> details(PRRef ref);
    /// Merge status and the viewer's merge permissions. Kept apart from `details` because GitHub works out
    /// mergeability in the background, so this is asked again until it has an answer.
    Task<QVariantMap> mergeInfo(PRRef ref);
    Task<QList<PRFile>> files(PRRef ref);
    /// Paths the viewer has marked as viewed on GitHub (and that haven't changed since).
    Task<QSet<QString>> viewedPaths(PRRef ref);
    /// The contents of a file at a commit.
    Task<QString> fileText(PRRef ref, QString path, QString sha);
    /// Markdown rendered as GitHub would render it in a comment on the given repository.
    Task<QString> renderMarkdown(QString text, QString repo);

    // Code owners
    /// Code owners (lower-cased handles) whose approval the PR still needs: owners of current files that
    /// no owner has approved. Nothing if the repository has no CODEOWNERS.
    Task<std::optional<QSet<QString>>> outstandingOwners(PRRef ref, QString baseBranch, QStringList paths, QStringList approvers);
    /// Files in the PR that the viewer is a code owner of, mapped to the owner entry that matched
    /// (their own handle, or one of their teams). Uses the base branch's CODEOWNERS, as GitHub does.
    /// Ownership through a catch-all rule such as `*` doesn't count, or every file would be marked.
    Task<QHash<QString, QString>> ownedFiles(PRRef ref, QString baseBranch, QString viewer, QStringList paths);

    // Changes
    Task<void> setViewed(bool viewed, QString path, QString pullRequestID);
    Task<void> setResolved(bool resolved, QString threadID);
    Task<void> reply(PRRef ref, qint64 commentID, QString body);
    /// Posts a standalone line comment straight away, outside any review.
    Task<void> addComment(PRRef ref, QString commitSHA, LineKey key, std::optional<LineKey> start, QString body);
    /// `meta` is the description of a comment that `details` handed out: its node ID and kind.
    Task<void> edit(QVariantMap meta, QString body);
    Task<void> remove(QVariantMap meta);
    Task<void> setReaction(QString content, QVariantMap meta, bool reacted);
    Task<void> submitReview(PRRef ref, QString commitSHA, QString event, QString body, QList<DraftComment> drafts);
    /// Merges the PR, or with `automatic` asks GitHub to merge it once its requirements are met.
    /// An empty headline or body leaves GitHub's default in place.
    /// `includeStack` makes auto-merge cover the pull requests below this one in its stack too.
    Task<void> merge(QString pullRequestID, QString method, QString headSHA, QString headline, QString body, bool automatic, bool includeStack = false);
    Task<void> disableAutoMerge(QString pullRequestID, bool includeStack = false);
    /// Merges a pull request that is in a stack, together with the unmerged ones below it, or with `queue`
    /// adds them all to the merge queue. GitHub does this in the background; this waits for the outcome.
    Task<void> mergeStack(PRRef ref, QString method, QString headSHA, QString headline, QString body, bool queue, bool bypass);
    Task<void> enqueue(QString pullRequestID, QString headSHA);
    Task<void> dequeue(QString entryID);
    /// Merges the base branch into the PR's branch.
    Task<void> updateBranch(QString pullRequestID, QString headSHA);
    Task<void> markReady(QString pullRequestID);
    Task<void> setOpen(bool open, QString pullRequestID);
    /// Adds a comment to the PR's conversation.
    Task<void> addIssueComment(QString pullRequestID, QString body);

    /// GitHub's reactions in the order it shows them, with the emoji for each.
    static const QList<QPair<QString, QString>> &reactionEmoji();

private:
    explicit GitHub(bool cacheOnly);

    struct Response {
        int status = 0;
        QByteArray body;
    };

    Task<QString> authToken();
    Task<Response> send(QString method, QString path, QString accept, std::optional<QJsonObject> body);
    Task<QJsonValue> request(QString method, QString path, std::optional<QJsonObject> body = std::nullopt);
    /// A request whose failure is an ordinary outcome: unreadable rules, a file that isn't there.
    Task<std::optional<QJsonValue>> tryRequest(QString method, QString path);
    /// A request whose answer isn't JSON: a file's contents, or rendered HTML.
    Task<QByteArray> rawRequest(QString method, QString path, QString accept, std::optional<QJsonObject> body = std::nullopt);
    Task<QJsonValue> graphQL(QString query, QJsonObject variables = {});
    /// Runs a mutation that takes a single input object. Unlike a query, any error means it didn't happen.
    Task<void> mutate(QString name, QString inputType, QJsonObject input);
    Response mockResponse(const QString &method, const QString &path, const std::optional<QJsonObject> &body) const;

    Task<std::optional<InboxItem>> inboxItem(QJsonValue node, QString viewer);
    Task<QVariantList> timeline(PRRef ref, QList<ReviewThread> threads);

    /// What a branch's rulesets ask of reviews before a PR can merge into it.
    struct ReviewRules {
        int requiredApprovals = 0;
        bool codeOwnersRequired = false;
    };
    Task<ReviewRules> reviewRules(PRRef ref, QString branch);
    /// The repository's CODEOWNERS at the given branch, from any of the three places GitHub looks.
    Task<std::optional<CodeOwners>> codeOwners(PRRef ref, QString branch);
    /// Teams the viewer belongs to, as lower-cased `org/team-slug`, including parents of nested teams.
    Task<QSet<QString>> teams();
    /// Member logins of a team given as `org/team-slug`, lower-cased. Empty if the team can't be read.
    Task<QSet<QString>> members(QString team);

    QNetworkAccessManager network;
    QString token;
    QString cachedViewerLogin;
    std::optional<QSet<QString>> viewerTeams;
    QHash<QString, std::optional<CodeOwners>> codeOwnersCache;
    QHash<QString, ReviewRules> reviewRulesCache;
    QHash<QString, QSet<QString>> teamMembersCache;
    QJsonObject mock;
    bool mocked = false;
    bool cacheOnly = false;
};
