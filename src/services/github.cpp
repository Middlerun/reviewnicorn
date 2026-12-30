#include "github.h"

#include "analysis.h"
#include "diff.h"
#include "shell.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QSaveFile>
#include <QTimer>
#include <QTimeZone>
#include <QUrl>
#include <QUuid>

namespace {

QString text(const QJsonValue &value) { return value.toString(); }

QDateTime date(const QJsonValue &value) {
    const QDateTime parsed = QDateTime::fromString(value.toString(), Qt::ISODate);
    return parsed.isValid() ? parsed : QDateTime::fromMSecsSinceEpoch(0, QTimeZone::UTC);
}

User user(const QJsonValue &value) {
    return User{text(value["login"]), text(value["avatarUrl"])};
}

QString encodedPath(const QString &path) {
    return QString::fromLatin1(QUrl::toPercentEncoding(path, "/"));
}

QStringList logins(const QJsonValue &reviews, const QString &state) {
    QStringList result;
    for (const QJsonValue review : reviews["nodes"].toArray()) {
        const QString login = text(review["author"]["login"]);
        if (text(review["state"]) == state && !login.isEmpty()) result.append(login);
    }
    return result;
}

QJsonObject prVariables(const PRRef &ref) {
    return {{"owner", ref.owner}, {"repo", ref.repo}, {"number", ref.number}};
}

/// Sidebar rows only say whether a PR is fully approved when it has this many files or fewer,
/// since code-owner approval can't be judged from part of the file list.
constexpr int approvalFileLimit = 100;

const QString reactionFields = QStringLiteral("reactionGroups { content viewerHasReacted reactors { totalCount } }");
const QString metaFields = QStringLiteral("id body viewerCanUpdate viewerCanDelete ") + reactionFields;

const QString inboxFields = QStringLiteral(R"(
    number title state isDraft updatedAt additions deletions changedFiles
    isInMergeQueue mergedBy { login } baseRefName reviewDecision
    latestOpinionatedReviews(first: 30) { nodes { state author { login } } }
    viewerLatestReview { state submittedAt }
    files(first: %1) { nodes { path } }
    author { login avatarUrl }
    repository { name owner { login } }
    stackEntry { position stack { size } }
)").arg(approvalFileLimit);

QVariantList reactions(const QJsonValue &node) {
    QVariantList result;
    for (const QJsonValue group : node["reactionGroups"].toArray()) {
        const QString content = text(group["content"]);
        const int count = group["reactors"]["totalCount"].toInt();
        if (content.isEmpty() || count <= 0) continue;
        QString emoji = QStringLiteral("?");
        for (const auto &[name, symbol] : GitHub::reactionEmoji()) {
            if (name == content) emoji = symbol;
        }
        result.append(QVariantMap{{"content", content}, {"count", count}, {"viewerReacted", group["viewerHasReacted"].toBool()}, {"emoji", emoji}});
    }
    return result;
}

/// What the viewer can do with a comment, review or description, and what it takes to do it.
QVariantMap meta(const QJsonValue &node, const QString &kind, bool deletable = true) {
    const QString id = text(node["id"]);
    if (id.isEmpty()) return {};
    return {
        {"nodeID", id},
        {"kind", kind},
        {"body", text(node["body"])}, // the Markdown source, for editing
        {"canEdit", node["viewerCanUpdate"].toBool()},
        {"canDelete", deletable && node["viewerCanDelete"].toBool()},
        {"reactions", reactions(node)},
    };
}

} // namespace

const QList<QPair<QString, QString>> &GitHub::reactionEmoji() {
    static const QList<QPair<QString, QString>> list = {
        {"THUMBS_UP", "👍"}, {"THUMBS_DOWN", "👎"}, {"LAUGH", "😄"}, {"HOORAY", "🎉"},
        {"CONFUSED", "😕"}, {"HEART", "❤️"}, {"ROCKET", "🚀"}, {"EYES", "👀"},
    };
    return list;
}

// MARK: Response cache

namespace {

/// Answers that haven't been fetched again for this long are deleted when the app starts.
constexpr int cacheDays = 30;

QString cacheFolder() { return Paths::root() + QStringLiteral("/github"); }

/// Whether a request only reads, so its answer can stand in for asking again.
bool isCacheable(const QString &method, const QString &path, const std::optional<QJsonObject> &body) {
    if (method == QLatin1String("GET")) return true;
    if (method != QLatin1String("POST")) return false;
    if (path == QLatin1String("/markdown")) return true;
    return path == QLatin1String("/graphql") && body && !body->value("query").toString().trimmed().startsWith(QLatin1String("mutation"));
}

/// The file an answer is kept in: named by everything that decides the answer.
QString cacheFile(const QString &method, const QString &path, const QString &accept, const QByteArray &payload) {
    QCryptographicHash hash(QCryptographicHash::Sha256);
    for (const QByteArray &part : {method.toUtf8(), path.toUtf8(), accept.toUtf8(), payload}) {
        hash.addData(part);
        hash.addData(QByteArrayView("\0", 1));
    }
    return cacheFolder() + u'/' + QString::fromLatin1(hash.result().toHex());
}

/// A kept answer is its status on the first line, then the body.
bool readCached(const QString &path, int &status, QByteArray &body) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return false;
    status = file.readLine().trimmed().toInt();
    body = file.readAll();
    return status != 0;
}

void writeCached(const QString &path, int status, const QByteArray &body) {
    QDir().mkpath(cacheFolder());
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) return;
    file.write(QByteArray::number(status) + '\n' + body);
    if (file.commit()) QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
}

/// Whether an answer is worth keeping: a success, or a plain "not there" (a repository without
/// CODEOWNERS answers that every time). A GraphQL answer must carry data; one with only errors is a failure.
bool isKeepable(const QString &path, int status, const QByteArray &body) {
    if (status == 404) return true;
    if (status < 200 || status >= 300) return false;
    return path != QLatin1String("/graphql") || QJsonDocument::fromJson(body).object().value("data").isObject();
}

/// Every fetch rewrites its file, so a file's age is how long ago its request was last made.
void pruneCache() {
    const QDateTime cutoff = QDateTime::currentDateTime().addDays(-cacheDays);
    QDirIterator files(cacheFolder(), QDir::Files);
    while (files.hasNext()) {
        const QFileInfo info = files.nextFileInfo();
        if (info.lastModified() < cutoff) QFile::remove(info.filePath());
    }
}

} // namespace

GitHub &GitHub::shared() {
    static GitHub instance(false);
    return instance;
}

GitHub &GitHub::cached() {
    static GitHub instance(true);
    return instance;
}

GitHub::GitHub(bool cacheOnly) : cacheOnly(cacheOnly) {
    if (!cacheOnly) QTimer::singleShot(0, qApp, [] { pruneCache(); });
    const QString fixture = qEnvironmentVariable("REVIEWNICORN_MOCK");
    if (fixture.isEmpty()) return;
    QFile file(fixture);
    if (file.open(QIODevice::ReadOnly)) mock = QJsonDocument::fromJson(file.readAll()).object();
    if (mock.isEmpty()) qWarning("REVIEWNICORN_MOCK: couldn't read a fixture from %s", qPrintable(fixture));
    mocked = true;
}

// MARK: Transport

Task<QString> GitHub::authToken() {
    if (!token.isEmpty()) co_return token;
    const ShellResult result = co_await Shell::run("gh", {"auth", "token"});
    const QString value = result.text().trimmed();
    if (result.status != 0 || value.isEmpty()) {
        throw Error(QStringLiteral("Not signed in to GitHub. Run `gh auth login` in a terminal, then retry."));
    }
    token = value;
    co_return value;
}

Task<GitHub::Response> GitHub::send(QString method, QString path, QString accept, std::optional<QJsonObject> body) {
    if (mocked) {
        // A fixture stands in for GitHub and nothing is kept, so there is nothing stale to show first.
        if (cacheOnly) throw Error(QStringLiteral("Not kept from last time."));
        // Dev aid: REVIEWNICORN_MOCK_DELAY=<milliseconds> makes changes take that long, as they do on a
        // real connection, so what the interface shows in the meantime can be looked at.
        if (const int delay = qEnvironmentVariableIntValue("REVIEWNICORN_MOCK_DELAY"); delay > 0 && !isCacheable(method, path, body)) {
            co_await sleepMs(delay);
        }
        co_return mockResponse(method, path, body);
    }

    const QByteArray payload = body ? QJsonDocument(*body).toJson(QJsonDocument::Compact) : QByteArray();
    const bool cacheable = isCacheable(method, path, body);
    const QString kept = cacheable ? cacheFile(method, path, accept, payload) : QString();
    if (cacheOnly) {
        Response stored;
        if (!cacheable || !readCached(kept, stored.status, stored.body)) throw Error(QStringLiteral("Not kept from last time."));
        co_return stored;
    }

    const QString bearer = co_await authToken();
    QNetworkRequest request(QUrl(QStringLiteral("https://api.github.com") + path));
    request.setRawHeader("Authorization", "Bearer " + bearer.toUtf8());
    request.setRawHeader("Accept", accept.toUtf8());
    // The stack merge is newer than the version the rest of the app was written against.
    request.setRawHeader("X-GitHub-Api-Version", path.contains(QLatin1String("/merge-async")) ? "2026-03-10" : "2022-11-28");
    request.setRawHeader("User-Agent", "Reviewnicorn");
    request.setTransferTimeout(60'000);
    // Never forward the bearer token to another origin after a redirect.
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);
    if (body) request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");

    QNetworkReply *reply = network.sendCustomRequest(request, method.toUtf8(), payload);
    constexpr qint64 maxResponseBytes = 64 * 1024 * 1024;
    QObject::connect(reply, &QNetworkReply::downloadProgress, reply, [reply](qint64 received, qint64 total) {
        if (total > maxResponseBytes || received > maxResponseBytes) reply->abort();
    });
    Future<bool> done;
    QObject::connect(reply, &QNetworkReply::finished, reply, [done] { done.resolve(true); });
    co_await done;
    reply->deleteLater();

    const QByteArray responseBody = reply->readAll();
    Response response{reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), responseBody};
    if (response.status == 0) throw Error(QStringLiteral("GitHub: %1").arg(reply->errorString()));
    if (response.body.size() > maxResponseBytes) throw Error(QStringLiteral("GitHub: response was too large"));
    if (response.status == 401) token.clear();
    if (cacheable && isKeepable(path, response.status, response.body)) writeCached(kept, response.status, response.body);
    co_return response;
}

Task<QJsonValue> GitHub::request(QString method, QString path, std::optional<QJsonObject> body) {
    const Response response = co_await send(method, path, QStringLiteral("application/vnd.github+json"), body);
    const QJsonDocument document = QJsonDocument::fromJson(response.body);
    const QJsonValue json = document.isArray() ? QJsonValue(document.array()) : QJsonValue(document.object());
    if (response.status < 200 || response.status >= 300) {
        QString message = text(json["message"]);
        if (message.isEmpty()) message = QStringLiteral("HTTP %1").arg(response.status);
        QStringList details;
        for (const QJsonValue error : json["errors"].toArray()) {
            const QString detail = error.isString() ? error.toString() : text(error["message"]);
            if (!detail.isEmpty()) details.append(detail);
        }
        if (!details.isEmpty()) message += QStringLiteral(": ") + details.join(QStringLiteral("; "));
        throw Error(QStringLiteral("GitHub: ") + message);
    }
    co_return json;
}

Task<std::optional<QJsonValue>> GitHub::tryRequest(QString method, QString path) {
    try {
        co_return co_await request(method, path);
    } catch (const std::exception &) {
        co_return std::nullopt;
    }
}

Task<QByteArray> GitHub::rawRequest(QString method, QString path, QString accept, std::optional<QJsonObject> body) {
    const Response response = co_await send(method, path, accept, body);
    if (response.status < 200 || response.status >= 300) {
        QString message = text(QJsonDocument::fromJson(response.body).object().value("message"));
        if (message.isEmpty()) message = QStringLiteral("HTTP %1").arg(response.status);
        throw Error(QStringLiteral("GitHub: ") + message);
    }
    co_return response.body;
}

Task<QJsonValue> GitHub::graphQL(QString query, QJsonObject variables) {
    const QJsonValue json = co_await request("POST", "/graphql", QJsonObject{{"query", query}, {"variables", variables}});
    // Partial errors (for example a team the token can't see) still come with usable data.
    if (!json["data"].isObject()) {
        const QString message = text(json["errors"][0]["message"]);
        throw Error(QStringLiteral("GitHub: ") + (message.isEmpty() ? QStringLiteral("request failed") : message));
    }
    co_return json["data"];
}

Task<void> GitHub::mutate(QString name, QString inputType, QJsonObject input) {
    const QJsonValue json = co_await request("POST", "/graphql", QJsonObject{
        {"query", QStringLiteral("mutation($input: %1!) { %2(input: $input) { clientMutationId } }").arg(inputType, name)},
        {"variables", QJsonObject{{"input", input}}},
    });
    const QString message = text(json["errors"][0]["message"]);
    if (!message.isEmpty()) throw Error(QStringLiteral("GitHub: ") + message);
}

GitHub::Response GitHub::mockResponse(const QString &method, const QString &path, const std::optional<QJsonObject> &body) const {
    auto json = [](const QJsonValue &value) {
        return Response{200, value.isArray() ? QJsonDocument(value.toArray()).toJson() : QJsonDocument(value.toObject()).toJson()};
    };
    auto data = [&](const QJsonObject &value) { return json(QJsonObject{{"data", value}}); };
    const QJsonObject viewer{{"login", mock.value("viewer").toString("octocat")}};
    const Response missing{404, R"({"message":"Not Found"})"};

    if (path == QLatin1String("/graphql")) {
        const QString query = body ? body->value("query").toString() : QString();
        const QJsonObject variables = body ? body->value("variables").toObject() : QJsonObject();
        if (query.startsWith(QLatin1String("mutation"))) return data({});
        if (query.contains(QLatin1String("search(query"))) {
            // Each fixture row names the sidebar search it should turn up in.
            const QString wanted = variables.value("q").toString();
            const QString section = wanted.contains(QLatin1String("review-requested:@me")) && !wanted.contains(QLatin1String("user-review-requested"))
                ? QStringLiteral("requested")
                : wanted.contains(QLatin1String(" author:@me")) ? QStringLiteral("authored")
                : wanted.contains(QLatin1String("involves:@me")) ? QStringLiteral("active") : QStringLiteral("none");
            QJsonArray nodes;
            for (const QJsonValue node : mock.value("inbox").toArray()) {
                if (node["section"].toString() == section) nodes.append(node);
            }
            return data({{"viewer", viewer}, {"search", QJsonObject{{"nodes", nodes}}}});
        }
        if (query.contains(QLatin1String("timelineItems"))) {
            const QJsonObject items{{"pageInfo", QJsonObject{{"hasNextPage", false}}}, {"nodes", mock.value("timeline")}};
            return data({{"repository", QJsonObject{{"pullRequest", QJsonObject{{"timelineItems", items}}}}}});
        }
        if (query.contains(QLatin1String("viewerViewedState"))) {
            QJsonArray nodes;
            for (const QJsonValue path : mock.value("viewed").toArray()) {
                nodes.append(QJsonObject{{"path", path}, {"viewerViewedState", "VIEWED"}});
            }
            const QJsonObject files{{"pageInfo", QJsonObject{{"hasNextPage", false}}}, {"nodes", nodes}};
            return data({{"repository", QJsonObject{{"pullRequest", QJsonObject{{"files", files}}}}}});
        }
        if (query.contains(QLatin1String("mergeStateStatus"))) return data({{"repository", mock.value("merge")}});
        if (query.contains(QLatin1String("reviewThreads(first: 100)"))) {
            return data({{"viewer", viewer}, {"repository", QJsonObject{{"pullRequest", mock.value("pr")}}}});
        }
        if (query.contains(QLatin1String("changedFiles"))) {
            // A single sidebar row, looked up by number.
            QJsonValue found = QJsonValue::Null;
            for (const QJsonValue node : mock.value("inbox").toArray()) {
                if (node["number"].toInt() == variables.value("number").toInt()) found = node;
            }
            return data({{"viewer", viewer}, {"repository", QJsonObject{{"pullRequest", found}}}});
        }
        return data({{"viewer", viewer}});
    }
    if (path.contains(QLatin1String("/pulls/")) && path.contains(QLatin1String("/files?"))) {
        return json(path.endsWith(QLatin1String("page=1")) ? mock.value("files").toArray() : QJsonArray());
    }
    if (path == QLatin1String("/markdown")) {
        const QString source = body ? body->value("text").toString() : QString();
        return Response{200, QStringLiteral("<p>%1</p>").arg(source.toHtmlEscaped()).toUtf8()};
    }
    if (path.contains(QLatin1String("/contents/"))) {
        // File contents are keyed by path in the fixture.
        const QString file = QUrl::fromPercentEncoding(path.section(QLatin1String("/contents/"), 1).section(u'?', 0, 0).toLatin1());
        const QJsonValue contents = mock.value("contents").toObject().value(file);
        return contents.isString() ? Response{200, contents.toString().toUtf8()} : missing;
    }
    if (method != QLatin1String("GET")) return json(QJsonObject());
    return path.contains(QLatin1String("/rules/")) || path.startsWith(QLatin1String("/user/teams")) ? json(QJsonArray()) : missing;
}

// MARK: Inbox

Task<QList<InboxItem>> GitHub::search(QString query) {
    const QJsonValue data = co_await graphQL(QStringLiteral(R"(
        query($q: String!) {
          viewer { login }
          search(query: $q, type: ISSUE, first: 50) {
            nodes { ... on PullRequest { %1 } }
          }
        }
    )").arg(inboxFields), QJsonObject{{"q", query}});
    QList<InboxItem> items;
    const QString viewer = text(data["viewer"]["login"]);
    for (const QJsonValue node : data["search"]["nodes"].toArray()) {
        if (const auto item = co_await inboxItem(node, viewer)) items.append(*item);
    }
    co_return items;
}

Task<std::optional<GitHub::Lookup>> GitHub::inboxItem(PRRef ref) {
    const QJsonValue data = co_await graphQL(QStringLiteral(R"(
        query($owner: String!, $repo: String!, $number: Int!) {
          viewer { login }
          repository(owner: $owner, name: $repo) { pullRequest(number: $number) { %1 } }
        }
    )").arg(inboxFields), prVariables(ref));
    const QJsonValue node = data["repository"]["pullRequest"];
    const auto item = co_await inboxItem(node, text(data["viewer"]["login"]));
    if (!item) co_return std::nullopt;
    co_return Lookup{*item, text(node["state"]) == QLatin1String("OPEN")};
}

Task<std::optional<InboxItem>> GitHub::inboxItem(QJsonValue node, QString viewer) {
    const QString repo = text(node["repository"]["name"]);
    const QString owner = text(node["repository"]["owner"]["login"]);
    if (!node["number"].isDouble() || repo.isEmpty() || owner.isEmpty()) co_return std::nullopt;

    InboxItem item;
    item.ref = PRRef{owner, repo, node["number"].toInt()};
    if (!item.ref.valid()) co_return std::nullopt;
    item.changedFiles = node["changedFiles"].toInt();
    std::optional<QStringList> paths;
    if (item.changedFiles <= approvalFileLimit) {
        paths.emplace();
        for (const QJsonValue file : node["files"]["nodes"].toArray()) {
            if (file["path"].isString()) paths->append(text(file["path"]));
        }
    }
    item.approval = co_await approval(item.ref, text(node["baseRefName"]), text(node["reviewDecision"]),
                                      logins(node["latestOpinionatedReviews"], QStringLiteral("APPROVED")),
                                      logins(node["latestOpinionatedReviews"], QStringLiteral("CHANGES_REQUESTED")), paths, viewer);
    item.title = text(node["title"]);
    item.author = node["author"]["login"].toString(QStringLiteral("ghost"));
    item.avatarUrl = text(node["author"]["avatarUrl"]);
    item.isDraft = node["isDraft"].toBool();
    item.updatedAt = date(node["updatedAt"]);
    item.additions = node["additions"].toInt();
    item.deletions = node["deletions"].toInt();
    if (node["stackEntry"]["position"].isDouble()) {
        item.stackPosition = node["stackEntry"]["position"].toInt();
        item.stackSize = node["stackEntry"]["stack"]["size"].toInt(item.stackPosition);
    }
    item.state = node["state"].toString(QStringLiteral("OPEN"));
    item.isInMergeQueue = node["isInMergeQueue"].toBool();
    const QString mergedBy = text(node["mergedBy"]["login"]);
    item.mergedByViewer = !mergedBy.isEmpty() && mergedBy.compare(viewer, Qt::CaseInsensitive) == 0;
    if (text(node["viewerLatestReview"]["state"]) == QLatin1String("APPROVED")
        && node["viewerLatestReview"]["submittedAt"].isString()) {
        item.viewerApprovedAt = date(node["viewerLatestReview"]["submittedAt"]);
    }
    co_return item;
}

// MARK: Approval

Task<GitHub::ReviewRules> GitHub::reviewRules(PRRef ref, QString branch) {
    const QString key = ref.repoPath() + u'@' + branch;
    if (const auto cached = reviewRulesCache.constFind(key); cached != reviewRulesCache.constEnd()) co_return *cached;
    ReviewRules rules;
    // Unreadable rules are treated as no rules, and not cached, so a later refresh tries again.
    const auto json = co_await tryRequest("GET", QStringLiteral("/repos/%1/rules/branches/%2?per_page=100").arg(ref.repoPath(), encodedPath(branch)));
    if (!json) co_return rules;
    for (const QJsonValue rule : json->toArray()) {
        if (text(rule["type"]) != QLatin1String("pull_request")) continue;
        rules.requiredApprovals = qMax(rules.requiredApprovals, rule["parameters"]["required_approving_review_count"].toInt());
        if (rule["parameters"]["require_code_owner_review"].toBool()) rules.codeOwnersRequired = true;
    }
    reviewRulesCache.insert(key, rules);
    co_return rules;
}

Task<Approval> GitHub::approval(PRRef ref, QString baseBranch, QString reviewDecision, QStringList approvers, QStringList objectors,
                                std::optional<QStringList> paths, QString viewer) {
    const bool mine = approvers.contains(viewer, Qt::CaseInsensitive);
    const Approval partial = mine ? Approval::Mine : Approval::None;
    if (!reviewDecision.isEmpty()) co_return reviewDecision == QLatin1String("APPROVED") ? Approval::Full : partial;
    if (approvers.isEmpty() || !objectors.isEmpty()) co_return partial;
    const ReviewRules rules = co_await reviewRules(ref, baseBranch);
    if (approvers.size() < rules.requiredApprovals) co_return partial;
    if (rules.codeOwnersRequired) {
        if (!paths) co_return partial;
        const auto outstanding = co_await outstandingOwners(ref, baseBranch, *paths, approvers);
        if (outstanding && !outstanding->isEmpty()) co_return partial;
    }
    co_return Approval::Full;
}

Task<QString> GitHub::viewerLogin() {
    if (!cachedViewerLogin.isEmpty()) co_return cachedViewerLogin;
    const QJsonValue data = co_await graphQL(QStringLiteral("query { viewer { login } }"));
    cachedViewerLogin = text(data["viewer"]["login"]);
    co_return cachedViewerLogin;
}

Task<std::optional<QDateTime>> GitHub::lastInvolvement(PRRef ref, QString viewer) {
    const QJsonValue data = co_await graphQL(QStringLiteral(R"(
        query($owner: String!, $repo: String!, $number: Int!) {
          repository(owner: $owner, name: $repo) { pullRequest(number: $number) {
            comments(last: 50) { nodes { createdAt body author { login } } }
            reviews(last: 50) { nodes { createdAt body author { login } } }
            reviewThreads(last: 100) { nodes { comments(last: 30) { nodes { createdAt body author { login } } } } }
          } }
        }
    )"), prVariables(ref));
    const QJsonValue pr = data["repository"]["pullRequest"];
    const QString me = viewer.toLower();
    std::optional<QDateTime> latest;
    auto note = [&](const QJsonValue &node) {
        const QDateTime when = date(node["createdAt"]);
        if (!latest || when > *latest) latest = when;
    };
    auto isMine = [&](const QJsonValue &node) { return text(node["author"]["login"]).toLower() == me; };
    auto mentionsMe = [&](const QJsonValue &node) { return text(node["body"]).toLower().contains(u'@' + me); };

    for (const char *kind : {"comments", "reviews"}) {
        for (const QJsonValue node : pr[QLatin1String(kind)]["nodes"].toArray()) {
            if (isMine(node) || mentionsMe(node)) note(node);
        }
    }
    for (const QJsonValue thread : pr["reviewThreads"]["nodes"].toArray()) {
        bool joined = false;
        for (const QJsonValue node : thread["comments"]["nodes"].toArray()) {
            if (isMine(node)) joined = true;
            // Once the viewer has commented in a thread, later comments there are replies to them.
            if (joined || mentionsMe(node)) note(node);
        }
    }
    co_return latest;
}

// MARK: Pull request

Task<PRDetails> GitHub::details(PRRef ref) {
    const QJsonValue data = co_await graphQL(QStringLiteral(R"(
        query($owner: String!, $repo: String!, $number: Int!) {
          viewer { login }
          repository(owner: $owner, name: $repo) {
            pullRequest(number: $number) {
              id title body bodyHTML state isDraft isInMergeQueue mergedBy { login } url createdAt
              viewerCanUpdate %1
              author { login avatarUrl }
              baseRefName headRefName headRefOid
              additions deletions reviewDecision
              reviewThreads(first: 100) { nodes {
                id isResolved isOutdated path line originalLine diffSide startLine
                comments(first: 50) { nodes { databaseId bodyHTML diffHunk createdAt author { login avatarUrl } %2 } }
              } }
              stackEntry { position }
              stack { number baseRefName entries(first: 50) { nodes {
                position pullRequest { number title state isDraft }
              } } }
              reviewRequests(first: 50) { nodes { asCodeOwner requestedReviewer {
                ... on User { login avatarUrl }
                ... on Team { name slug }
              } } }
              latestOpinionatedReviews(first: 50) { nodes { state author { login avatarUrl } } }
              latestReviews(first: 50) { nodes { state author { login avatarUrl } } }
              commits(last: 1) { nodes { commit { statusCheckRollup { contexts(first: 100) { nodes {
                __typename
                ... on CheckRun { id name status conclusion detailsUrl isRequired(pullRequestNumber: $number) }
                ... on StatusContext { id context state targetUrl isRequired(pullRequestNumber: $number) }
              } } } } } }
            }
          }
        }
    )").arg(reactionFields, metaFields), prVariables(ref));
    const QJsonValue pr = data["repository"]["pullRequest"];
    PRDetails details;
    details.nodeID = text(pr["id"]);
    if (details.nodeID.isEmpty()) throw Error(QStringLiteral("Couldn't find pull request %1.").arg(ref.id()));

    for (const QJsonValue node : pr["reviewThreads"]["nodes"].toArray()) {
        ReviewThread thread;
        thread.id = text(node["id"]);
        thread.path = text(node["path"]);
        if (thread.id.isEmpty() || thread.path.isEmpty()) continue;
        thread.isResolved = node["isResolved"].toBool();
        thread.isOutdated = node["isOutdated"].toBool();
        thread.line = node["line"].toInt();
        thread.side = text(node["diffSide"]) == QLatin1String("LEFT") ? DiffSide::Left : DiffSide::Right;
        thread.startLine = node["startLine"].toInt();
        const QJsonArray comments = node["comments"]["nodes"].toArray();
        thread.diffHunk = text(comments.first()["diffHunk"]);
        for (const QJsonValue comment : comments) {
            QString id = text(comment["id"]);
            if (id.isEmpty()) id = QUuid::createUuid().toString(QUuid::WithoutBraces);
            thread.comments.append(ThreadComment{id, comment["databaseId"].toInteger(), user(comment["author"]), text(comment["bodyHTML"]),
                                                 date(comment["createdAt"]), meta(comment, QStringLiteral("reviewComment"))});
        }
        details.threads.append(thread);
    }

    // Reviewers: everyone who has reviewed, with requested reviewers shown as pending
    // (a re-request after a review puts them back to pending, as on GitHub). A later plain comment
    // does not replace an earlier approval, so approval state comes from the latest opinionated review.
    auto parsedState = [](const QString &state) {
        return state == QLatin1String("APPROVED") ? Reviewer::Approved
            : state == QLatin1String("CHANGES_REQUESTED") ? Reviewer::ChangesRequested
            : state == QLatin1String("DISMISSED") ? Reviewer::Dismissed : Reviewer::Commented;
    };
    QHash<QString, QString> opinionatedState;
    for (const QJsonValue review : pr["latestOpinionatedReviews"]["nodes"].toArray()) {
        const QString login = text(review["author"]["login"]);
        if (!login.isEmpty()) opinionatedState.insert(login.toLower(), text(review["state"]));
    }
    QSet<QString> reviewerLogins;
    auto addReviewer = [&](const QJsonValue &review, const QString &state) {
        const User author = user(review["author"]);
        if (author.isNull()) return;
        const QString key = author.login.toLower();
        if (reviewerLogins.contains(key)) return;
        reviewerLogins.insert(key);
        details.reviewers.append(Reviewer{author, parsedState(state), false, {}});
    };
    for (const QJsonValue review : pr["latestReviews"]["nodes"].toArray()) {
        const QString login = text(review["author"]["login"]);
        const QString state = opinionatedState.value(login.toLower(), text(review["state"]));
        addReviewer(review, state);
    }
    for (const QJsonValue review : pr["latestOpinionatedReviews"]["nodes"].toArray()) {
        const QString login = text(review["author"]["login"]);
        addReviewer(review, opinionatedState.value(login.toLower()));
    }
    for (const QJsonValue request : pr["reviewRequests"]["nodes"].toArray()) {
        const QJsonValue requested = request["requestedReviewer"];
        User reviewer = user(requested);
        // A team is shown by name, without an avatar.
        if (reviewer.isNull()) reviewer = User{text(requested["name"]), {}};
        if (reviewer.isNull()) continue;
        details.reviewers.removeIf([&](const Reviewer &existing) {
            return existing.user.login.compare(reviewer.login, Qt::CaseInsensitive) == 0;
        });
        const QString slug = text(requested["slug"]);
        const QString handle = slug.isEmpty() ? u'@' + reviewer.login : QStringLiteral("@%1/%2").arg(ref.owner, slug);
        details.reviewers.append(Reviewer{reviewer, Reviewer::Pending, request["asCodeOwner"].toBool(), handle.toLower()});
    }

    // Checks, in display order: what needs attention first, skipped checks last.
    static const QStringList stateOrder{"failure", "pending", "success", "neutral", "skipped"};
    const QJsonArray commits = pr["commits"]["nodes"].toArray();
    QList<QVariantMap> checks;
    for (const QJsonValue context : commits.last()["commit"]["statusCheckRollup"]["contexts"]["nodes"].toArray()) {
        QString name, state, url;
        if (text(context["__typename"]) == QLatin1String("CheckRun")) {
            name = text(context["name"]);
            const QString conclusion = text(context["conclusion"]);
            state = text(context["status"]) != QLatin1String("COMPLETED") ? QStringLiteral("pending")
                : conclusion == QLatin1String("SUCCESS") ? QStringLiteral("success")
                : conclusion == QLatin1String("SKIPPED") ? QStringLiteral("skipped")
                : QStringList{"NEUTRAL", "CANCELLED", "STALE"}.contains(conclusion) ? QStringLiteral("neutral")
                : QStringLiteral("failure");
            url = text(context["detailsUrl"]);
        } else {
            name = text(context["context"]);
            const QString status = text(context["state"]);
            state = status == QLatin1String("SUCCESS") ? QStringLiteral("success")
                : status == QLatin1String("PENDING") || status == QLatin1String("EXPECTED") ? QStringLiteral("pending")
                : QStringLiteral("failure");
            url = text(context["targetUrl"]);
        }
        if (name.isEmpty()) continue;
        const QString id = text(context["id"]);
        checks.append({{"id", id.isEmpty() ? name : id}, {"name", name}, {"state", state}, {"url", url},
                       {"isRequired", context["isRequired"].toBool()}});
    }
    std::stable_sort(checks.begin(), checks.end(), [](const QVariantMap &a, const QVariantMap &b) {
        const int rankA = stateOrder.indexOf(a["state"].toString()), rankB = stateOrder.indexOf(b["state"].toString());
        return rankA != rankB ? rankA < rankB : a["name"].toString().toLower() < b["name"].toString().toLower();
    });
    for (const QVariantMap &check : std::as_const(checks)) details.checks.append(check);

    if (pr["stackEntry"]["position"].isDouble() && pr["stack"].isObject()) {
        QList<QVariantMap> entries;
        for (const QJsonValue entry : pr["stack"]["entries"]["nodes"].toArray()) {
            if (!entry["position"].isDouble() || !entry["pullRequest"]["number"].isDouble()) continue;
            const PRRef entryRef{ref.owner, ref.repo, entry["pullRequest"]["number"].toInt()};
            entries.append({
                {"position", entry["position"].toInt()},
                {"id", entryRef.id()},
                {"number", entryRef.number},
                {"title", text(entry["pullRequest"]["title"])},
                {"state", entry["pullRequest"]["state"].toString(QStringLiteral("OPEN"))},
                {"isDraft", entry["pullRequest"]["isDraft"].toBool()},
            });
        }
        std::stable_sort(entries.begin(), entries.end(), [](const QVariantMap &a, const QVariantMap &b) {
            return a["position"].toInt() < b["position"].toInt();
        });
        QVariantList entryList;
        for (const QVariantMap &entry : std::as_const(entries)) entryList.append(entry);
        details.stack = {
            {"number", pr["stack"]["number"].toInt()},
            {"position", pr["stackEntry"]["position"].toInt()},
            {"baseRefName", text(pr["stack"]["baseRefName"])},
            {"entries", entryList},
        };
    }

    details.ref = ref;
    details.title = text(pr["title"]);
    details.body = text(pr["body"]);
    details.bodyHTML = text(pr["bodyHTML"]);
    details.descriptionMeta = QVariantMap{
        {"nodeID", details.nodeID}, {"kind", "description"}, {"body", details.body},
        {"canEdit", pr["viewerCanUpdate"].toBool()}, {"canDelete", false}, {"reactions", reactions(pr)},
    };
    details.state = pr["state"].toString(QStringLiteral("OPEN"));
    details.isDraft = pr["isDraft"].toBool();
    details.isInMergeQueue = pr["isInMergeQueue"].toBool();
    details.url = pr["url"].toString(QStringLiteral("https://github.com/%1/pull/%2").arg(ref.repoPath()).arg(ref.number));
    details.author = user(pr["author"]);
    details.createdAt = date(pr["createdAt"]);
    details.baseRefName = text(pr["baseRefName"]);
    details.headRefName = text(pr["headRefName"]);
    details.headSHA = text(pr["headRefOid"]);
    details.additions = pr["additions"].toInt();
    details.deletions = pr["deletions"].toInt();
    details.reviewDecision = text(pr["reviewDecision"]);
    details.viewerLogin = text(data["viewer"]["login"]);
    const QString mergedBy = text(pr["mergedBy"]["login"]);
    details.mergedByViewer = !mergedBy.isEmpty() && mergedBy.compare(details.viewerLogin, Qt::CaseInsensitive) == 0;
    details.timeline = co_await timeline(ref, details.threads);
    co_return details;
}

Task<QVariantList> GitHub::timeline(PRRef ref, QList<ReviewThread> threads) {
    QJsonArray nodes;
    QString cursor;
    do {
        QJsonObject variables = prVariables(ref);
        if (!cursor.isEmpty()) variables.insert("cursor", cursor);
        const QJsonValue data = co_await graphQL(QStringLiteral(R"(
            query($owner: String!, $repo: String!, $number: Int!, $cursor: String) {
              repository(owner: $owner, name: $repo) { pullRequest(number: $number) {
                timelineItems(first: 100, after: $cursor, itemTypes: [
                  ISSUE_COMMENT, PULL_REQUEST_REVIEW, PULL_REQUEST_COMMIT, HEAD_REF_FORCE_PUSHED_EVENT,
                  REVIEW_REQUESTED_EVENT, REVIEW_DISMISSED_EVENT, MERGED_EVENT, CLOSED_EVENT, REOPENED_EVENT,
                  READY_FOR_REVIEW_EVENT, CONVERT_TO_DRAFT_EVENT, ADDED_TO_STACK_EVENT, REMOVED_FROM_STACK_EVENT
                ]) {
                  pageInfo { hasNextPage endCursor }
                  nodes {
                    __typename
                    ... on IssueComment { bodyHTML createdAt author { login avatarUrl } %1 }
                    ... on PullRequestReview { bodyHTML state submittedAt author { login avatarUrl } comments(first: 100) { nodes { id } } %1 }
                    ... on PullRequestCommit { commit {
                      oid abbreviatedOid messageHeadline committedDate url
                      author { name user { login avatarUrl } }
                      statusCheckRollup { state }
                    } }
                    ... on HeadRefForcePushedEvent { id createdAt actor { login avatarUrl } }
                    ... on ReviewRequestedEvent { id createdAt actor { login avatarUrl } requestedReviewer { ... on User { login } ... on Team { name } } }
                    ... on ReviewDismissedEvent { id createdAt actor { login avatarUrl } }
                    ... on MergedEvent { id createdAt actor { login avatarUrl } mergeRefName }
                    ... on ClosedEvent { id createdAt actor { login avatarUrl } }
                    ... on ReopenedEvent { id createdAt actor { login avatarUrl } }
                    ... on ReadyForReviewEvent { id createdAt actor { login avatarUrl } }
                    ... on ConvertToDraftEvent { id createdAt actor { login avatarUrl } }
                    ... on AddedToStackEvent { id createdAt actor { login avatarUrl } }
                    ... on RemovedFromStackEvent { id createdAt actor { login avatarUrl } }
                  }
                }
              } }
            }
        )").arg(metaFields), variables);
        const QJsonValue connection = data["repository"]["pullRequest"]["timelineItems"];
        for (const QJsonValue node : connection["nodes"].toArray()) nodes.append(node);
        cursor = connection["pageInfo"]["hasNextPage"].toBool() ? text(connection["pageInfo"]["endCursor"]) : QString();
    } while (!cursor.isEmpty() && nodes.size() < 1'000);

    // A thread belongs to the review that contains its first comment.
    QHash<QString, int> threadByFirstComment;
    for (int index = 0; index < threads.size(); index++) {
        if (!threads[index].comments.isEmpty()) threadByFirstComment.insert(threads[index].comments.first().id, index);
    }
    auto threadList = [&](const QList<int> &indexes) {
        QVariantList list;
        for (int index : indexes) list.append(threads[index].toVariant());
        return list;
    };

    QVariantList items;
    QSet<int> claimed;
    for (const QJsonValue node : std::as_const(nodes)) {
        QString id = text(node["id"]);
        if (id.isEmpty()) id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        const QString type = text(node["__typename"]);
        auto event = [&](const char *icon, const QString &description) {
            items.append(QVariantMap{{"kind", "event"}, {"id", id}, {"actor", user(node["actor"]).toVariant()},
                                     {"date", date(node["createdAt"]).toMSecsSinceEpoch()}, {"icon", icon}, {"text", description}});
        };
        if (type == QLatin1String("IssueComment")) {
            items.append(QVariantMap{{"kind", "comment"}, {"id", id}, {"author", user(node["author"]).toVariant()},
                                     {"bodyHTML", text(node["bodyHTML"])}, {"date", date(node["createdAt"]).toMSecsSinceEpoch()},
                                     {"meta", meta(node, QStringLiteral("issueComment"))}});
        } else if (type == QLatin1String("PullRequestReview")) {
            const QString state = text(node["state"]);
            const QString html = text(node["bodyHTML"]);
            QList<int> indexes;
            for (const QJsonValue comment : node["comments"]["nodes"].toArray()) {
                const auto found = threadByFirstComment.constFind(text(comment["id"]));
                if (found != threadByFirstComment.constEnd()) indexes.append(*found);
            }
            // Skip pending reviews, and reviews that only hold replies to threads shown elsewhere.
            if (state == QLatin1String("PENDING") || (state == QLatin1String("COMMENTED") && html.isEmpty() && indexes.isEmpty())) continue;
            for (int index : std::as_const(indexes)) claimed.insert(index);
            // A submitted review can be edited but not deleted.
            items.append(QVariantMap{{"kind", "review"}, {"id", id}, {"author", user(node["author"]).toVariant()}, {"bodyHTML", html},
                                     {"date", date(node["submittedAt"]).toMSecsSinceEpoch()}, {"reviewState", state},
                                     {"meta", meta(node, QStringLiteral("review"), false)}, {"threads", threadList(indexes)}});
        } else if (type == QLatin1String("PullRequestCommit")) {
            const QJsonValue commit = node["commit"];
            const QString oid = text(commit["oid"]);
            if (oid.isEmpty()) continue;
            const QString rollup = text(commit["statusCheckRollup"]["state"]);
            const QString checks = rollup == QLatin1String("SUCCESS") ? QStringLiteral("success")
                : rollup == QLatin1String("FAILURE") || rollup == QLatin1String("ERROR") ? QStringLiteral("failure")
                : rollup == QLatin1String("PENDING") || rollup == QLatin1String("EXPECTED") ? QStringLiteral("pending") : QString();
            const QVariantMap info{
                {"id", oid},
                {"abbreviatedOID", commit["abbreviatedOid"].toString(oid.left(7))},
                {"headline", text(commit["messageHeadline"])},
                {"author", user(commit["author"]["user"]).toVariant()},
                {"authorName", text(commit["author"]["name"])},
                {"date", date(commit["committedDate"]).toMSecsSinceEpoch()},
                {"url", text(commit["url"])},
                {"checks", checks},
            };
            // A run of consecutive commits is one entry.
            if (!items.isEmpty() && items.last().toMap().value("kind") == QLatin1String("commits")) {
                QVariantMap group = items.last().toMap();
                group["commits"] = group["commits"].toList() << info;
                items.last() = group;
            } else {
                items.append(QVariantMap{{"kind", "commits"}, {"id", QStringLiteral("commits-") + oid}, {"commits", QVariantList{info}}});
            }
        } else if (type == QLatin1String("HeadRefForcePushedEvent")) {
            event("refresh-cw", QStringLiteral("force-pushed the branch"));
        } else if (type == QLatin1String("ReviewRequestedEvent")) {
            QString reviewer = text(node["requestedReviewer"]["login"]);
            if (reviewer.isEmpty()) reviewer = node["requestedReviewer"]["name"].toString(QStringLiteral("someone"));
            event("eye", QStringLiteral("requested a review from %1").arg(reviewer));
        } else if (type == QLatin1String("ReviewDismissedEvent")) {
            event("x", QStringLiteral("dismissed a review"));
        } else if (type == QLatin1String("MergedEvent")) {
            event("git-merge", QStringLiteral("merged this into %1").arg(node["mergeRefName"].toString(QStringLiteral("the base branch"))));
        } else if (type == QLatin1String("ClosedEvent")) {
            event("circle-x", QStringLiteral("closed this"));
        } else if (type == QLatin1String("ReopenedEvent")) {
            event("undo-2", QStringLiteral("reopened this"));
        } else if (type == QLatin1String("ReadyForReviewEvent")) {
            event("circle-check", QStringLiteral("marked this ready for review"));
        } else if (type == QLatin1String("ConvertToDraftEvent")) {
            event("pencil", QStringLiteral("converted this to a draft"));
        } else if (type == QLatin1String("AddedToStackEvent")) {
            event("layers", QStringLiteral("added this to a stack"));
        } else if (type == QLatin1String("RemovedFromStackEvent")) {
            event("layers", QStringLiteral("removed this from a stack"));
        }
    }
    // Threads whose review wasn't in the timeline still need a home.
    QList<int> orphans;
    for (int index = 0; index < threads.size(); index++) {
        if (!claimed.contains(index)) orphans.append(index);
    }
    if (!orphans.isEmpty() && !threads[orphans.first()].comments.isEmpty()) {
        const ThreadComment &first = threads[orphans.first()].comments.first();
        items.append(QVariantMap{{"kind", "review"}, {"id", "orphan-threads"}, {"author", first.author.toVariant()}, {"bodyHTML", QString()},
                                 {"date", first.date.toMSecsSinceEpoch()}, {"reviewState", "COMMENTED"}, {"meta", QVariantMap()},
                                 {"threads", threadList(orphans)}});
    }
    co_return items;
}

Task<QVariantMap> GitHub::mergeInfo(PRRef ref) {
    const QJsonValue data = co_await graphQL(QStringLiteral(R"(
        query($owner: String!, $repo: String!, $number: Int!) {
          repository(owner: $owner, name: $repo) {
            mergeCommitAllowed squashMergeAllowed rebaseMergeAllowed viewerDefaultMergeMethod viewerPermission
            pullRequest(number: $number) {
              mergeable mergeStateStatus
              viewerCanMergeAsAdmin viewerCanUpdateBranch viewerCanClose viewerCanReopen viewerCanUpdate
              viewerCanEnableAutoMerge viewerCanDisableAutoMerge
              autoMergeRequest { mergeMethod enabledBy { login } }
              isMergeQueueEnabled
              mergeQueueEntry { id position state }
              mergeHeadline: viewerMergeHeadlineText(mergeType: MERGE)
              mergeBody: viewerMergeBodyText(mergeType: MERGE)
              squashHeadline: viewerMergeHeadlineText(mergeType: SQUASH)
              squashBody: viewerMergeBodyText(mergeType: SQUASH)
            }
          }
        }
    )"), prVariables(ref));
    const QJsonValue repo = data["repository"];
    const QJsonValue pr = repo["pullRequest"];
    if (!pr.isObject()) throw Error(QStringLiteral("Couldn't find pull request %1.").arg(ref.id()));

    // Merge methods the repository allows, in GitHub's order.
    QStringList allowed;
    if (repo["mergeCommitAllowed"].toBool()) allowed.append(QStringLiteral("MERGE"));
    if (repo["squashMergeAllowed"].toBool()) allowed.append(QStringLiteral("SQUASH"));
    if (repo["rebaseMergeAllowed"].toBool()) allowed.append(QStringLiteral("REBASE"));
    const QString preferred = text(repo["viewerDefaultMergeMethod"]);
    const QString status = pr["mergeStateStatus"].toString(QStringLiteral("UNKNOWN"));
    const QString mergeable = text(pr["mergeable"]);

    QVariantMap info{
        {"mergeable", mergeable == QLatin1String("MERGEABLE") ? "mergeable" : mergeable == QLatin1String("CONFLICTING") ? "conflicting" : "unknown"},
        {"status", status},
        // Requirements are met and GitHub will accept a merge now.
        {"isReady", QStringList{"CLEAN", "UNSTABLE", "HAS_HOOKS"}.contains(status)},
        {"allowedMethods", allowed},
        {"defaultMethod", allowed.contains(preferred) ? preferred : allowed.value(0, QStringLiteral("MERGE"))},
        // The viewer has write access to the repository.
        {"canMerge", QStringList{"ADMIN", "MAINTAIN", "WRITE"}.contains(text(repo["viewerPermission"]))},
        // The viewer may merge even though requirements aren't met.
        {"canBypass", pr["viewerCanMergeAsAdmin"].toBool()},
        {"canUpdateBranch", pr["viewerCanUpdateBranch"].toBool()},
        {"canClose", pr["viewerCanClose"].toBool()},
        {"canReopen", pr["viewerCanReopen"].toBool()},
        {"canMarkReady", pr["viewerCanUpdate"].toBool()},
        {"canEnableAutoMerge", pr["viewerCanEnableAutoMerge"].toBool()},
        {"canDisableAutoMerge", pr["viewerCanDisableAutoMerge"].toBool()},
        // The base branch merges through a merge queue instead of directly.
        {"usesMergeQueue", pr["isMergeQueueEnabled"].toBool()},
        // The commit message GitHub would use by default for each method.
        {"messages", QVariantMap{
            {"MERGE", QVariantMap{{"headline", text(pr["mergeHeadline"])}, {"body", text(pr["mergeBody"])}}},
            {"SQUASH", QVariantMap{{"headline", text(pr["squashHeadline"])}, {"body", text(pr["squashBody"])}}},
        }},
    };
    const QString autoMethod = text(pr["autoMergeRequest"]["mergeMethod"]);
    if (QStringList{"MERGE", "SQUASH", "REBASE"}.contains(autoMethod)) {
        info["autoMerge"] = QVariantMap{{"method", autoMethod}, {"enabledBy", text(pr["autoMergeRequest"]["enabledBy"]["login"])}};
    }
    const QString entryID = text(pr["mergeQueueEntry"]["id"]);
    if (!entryID.isEmpty()) {
        info["queueEntry"] = QVariantMap{{"id", entryID}, {"position", pr["mergeQueueEntry"]["position"].toInt()},
                                         {"state", text(pr["mergeQueueEntry"]["state"])}};
    }
    co_return info;
}

Task<QList<PRFile>> GitHub::files(PRRef ref) {
    QList<PRFile> files;
    for (int page = 1; page <= 30; page++) {
        const QJsonValue json = co_await request("GET", QStringLiteral("/repos/%1/pulls/%2/files?per_page=100&page=%3")
                                                            .arg(ref.repoPath()).arg(ref.number).arg(page));
        const QJsonArray batch = json.toArray();
        for (const QJsonValue entry : batch) {
            PRFile file;
            file.path = text(entry["filename"]);
            if (file.path.isEmpty()) continue;
            file.previousPath = text(entry["previous_filename"]);
            file.status = entry["status"].toString(QStringLiteral("modified"));
            file.additions = entry["additions"].toInt();
            file.deletions = entry["deletions"].toInt();
            file.sha = text(entry["sha"]);
            file.hasPatch = entry["patch"].isString();
            if (file.hasPatch) file.hunks = DiffParser::parse(text(entry["patch"]), file.path);
            files.append(file);
        }
        if (batch.size() < 100) break;
    }
    co_return files;
}

Task<QSet<QString>> GitHub::viewedPaths(PRRef ref) {
    QSet<QString> viewed;
    QString cursor;
    do {
        QJsonObject variables = prVariables(ref);
        if (!cursor.isEmpty()) variables.insert("cursor", cursor);
        const QJsonValue data = co_await graphQL(QStringLiteral(R"(
            query($owner: String!, $repo: String!, $number: Int!, $cursor: String) {
              repository(owner: $owner, name: $repo) {
                pullRequest(number: $number) {
                  files(first: 100, after: $cursor) {
                    pageInfo { hasNextPage endCursor }
                    nodes { path viewerViewedState }
                  }
                }
              }
            }
        )"), variables);
        const QJsonValue connection = data["repository"]["pullRequest"]["files"];
        for (const QJsonValue node : connection["nodes"].toArray()) {
            if (text(node["viewerViewedState"]) == QLatin1String("VIEWED") && node["path"].isString()) viewed.insert(text(node["path"]));
        }
        cursor = connection["pageInfo"]["hasNextPage"].toBool() ? text(connection["pageInfo"]["endCursor"]) : QString();
    } while (!cursor.isEmpty());
    co_return viewed;
}

Task<QString> GitHub::fileText(PRRef ref, QString path, QString sha) {
    const QByteArray data = co_await rawRequest("GET", QStringLiteral("/repos/%1/contents/%2?ref=%3").arg(ref.repoPath(), encodedPath(path), sha),
                                                QStringLiteral("application/vnd.github.raw+json"));
    co_return QString::fromUtf8(data);
}

Task<QString> GitHub::renderMarkdown(QString markdown, QString repo) {
    const QByteArray data = co_await rawRequest("POST", "/markdown", QStringLiteral("application/vnd.github+json"),
                                                QJsonObject{{"text", markdown}, {"mode", "gfm"}, {"context", repo}});
    co_return QString::fromUtf8(data);
}

// MARK: Code owners

Task<std::optional<CodeOwners>> GitHub::codeOwners(PRRef ref, QString branch) {
    const QString key = ref.repoPath() + u'@' + branch;
    if (const auto cached = codeOwnersCache.constFind(key); cached != codeOwnersCache.constEnd()) co_return *cached;
    std::optional<CodeOwners> found;
    const QString encodedBranch = QString::fromLatin1(QUrl::toPercentEncoding(branch));
    for (const char *path : {".github/CODEOWNERS", "CODEOWNERS", "docs/CODEOWNERS"}) {
        const auto json = co_await tryRequest("GET", QStringLiteral("/repos/%1/contents/%2?ref=%3").arg(ref.repoPath(), QLatin1String(path), encodedBranch));
        if (!json || !(*json)["content"].isString()) continue;
        found = CodeOwners(QString::fromUtf8(QByteArray::fromBase64(text((*json)["content"]).toLatin1())));
        break;
    }
    codeOwnersCache.insert(key, found);
    co_return found;
}

Task<QSet<QString>> GitHub::teams() {
    if (viewerTeams) co_return *viewerTeams;
    QSet<QString> result;
    for (int page = 1; page <= 10; page++) {
        const auto json = co_await tryRequest("GET", QStringLiteral("/user/teams?per_page=100&page=%1").arg(page));
        if (!json) break;
        const QJsonArray batch = json->toArray();
        for (const QJsonValue team : batch) {
            const QString org = text(team["organization"]["login"]), slug = text(team["slug"]);
            if (org.isEmpty() || slug.isEmpty()) continue;
            result.insert((org + u'/' + slug).toLower());
            const QString parent = text(team["parent"]["slug"]);
            if (!parent.isEmpty()) result.insert((org + u'/' + parent).toLower());
        }
        if (batch.size() < 100) break;
    }
    viewerTeams = result;
    co_return result;
}

Task<QSet<QString>> GitHub::members(QString team) {
    if (const auto cached = teamMembersCache.constFind(team); cached != teamMembersCache.constEnd()) co_return *cached;
    const QStringList parts = team.split(u'/');
    if (parts.size() != 2) co_return QSet<QString>();
    QSet<QString> members;
    try {
        const QJsonValue data = co_await graphQL(QStringLiteral(R"(
            query($org: String!, $slug: String!) {
              organization(login: $org) { team(slug: $slug) { members(first: 100) { nodes { login } } } }
            }
        )"), QJsonObject{{"org", parts[0]}, {"slug", parts[1]}});
        for (const QJsonValue node : data["organization"]["team"]["members"]["nodes"].toArray()) {
            if (node["login"].isString()) members.insert(text(node["login"]).toLower());
        }
    } catch (const std::exception &) {
        co_return QSet<QString>();
    }
    teamMembersCache.insert(team, members);
    co_return members;
}

Task<std::optional<QSet<QString>>> GitHub::outstandingOwners(PRRef ref, QString baseBranch, QStringList paths, QStringList approvers) {
    const auto owners = co_await codeOwners(ref, baseBranch);
    if (!owners) co_return std::nullopt;
    QSet<QString> lowered;
    for (const QString &approver : std::as_const(approvers)) lowered.insert(approver.toLower());
    QHash<QString, QSet<QString>> teamMembers;
    if (!lowered.isEmpty()) {
        // Team membership only matters for deciding whether an approver speaks for a team. The viewer's own
        // teams come from their profile, which works even when the organization's member list can't be read
        // or is longer than one page.
        const QSet<QString> mine = co_await teams();
        const QString viewer = (co_await viewerLogin()).toLower();
        QSet<QString> teamNames;
        for (const QString &path : std::as_const(paths)) {
            for (const QString &owner : owners->owners(path)) {
                const QString name = owner.toLower().mid(1);
                if (name.contains(u'/')) teamNames.insert(name);
            }
        }
        for (const QString &team : std::as_const(teamNames)) {
            QSet<QString> teamMembersIn = co_await members(team);
            if (mine.contains(team)) teamMembersIn.insert(viewer);
            teamMembers.insert(team, teamMembersIn);
        }
    }
    co_return owners->outstandingOwners(paths, lowered, teamMembers);
}

Task<QHash<QString, QString>> GitHub::ownedFiles(PRRef ref, QString baseBranch, QString viewer, QStringList paths) {
    QHash<QString, QString> owned;
    const auto owners = co_await codeOwners(ref, baseBranch);
    if (!owners) co_return owned;
    const QSet<QString> mine = co_await teams();
    const QString me = u'@' + viewer.toLower();
    for (const QString &path : std::as_const(paths)) {
        for (const QString &owner : owners->specificOwners(path)) {
            const QString lower = owner.toLower();
            if (lower == me || (lower.startsWith(u'@') && mine.contains(lower.mid(1)))) {
                owned.insert(path, owner);
                break;
            }
        }
    }
    co_return owned;
}

// MARK: Changes

Task<void> GitHub::setViewed(bool viewed, QString path, QString pullRequestID) {
    const QString mutation = viewed ? QStringLiteral("markFileAsViewed") : QStringLiteral("unmarkFileAsViewed");
    co_await graphQL(QStringLiteral("mutation($id: ID!, $path: String!) { %1(input: { pullRequestId: $id, path: $path }) { clientMutationId } }").arg(mutation),
                     QJsonObject{{"id", pullRequestID}, {"path", path}});
}

Task<void> GitHub::setResolved(bool resolved, QString threadID) {
    const QString mutation = resolved ? QStringLiteral("resolveReviewThread") : QStringLiteral("unresolveReviewThread");
    co_await graphQL(QStringLiteral("mutation($id: ID!) { %1(input: { threadId: $id }) { clientMutationId } }").arg(mutation),
                     QJsonObject{{"id", threadID}});
}

Task<void> GitHub::reply(PRRef ref, qint64 commentID, QString body) {
    co_await request("POST", QStringLiteral("/repos/%1/pulls/%2/comments/%3/replies").arg(ref.repoPath()).arg(ref.number).arg(commentID),
                     QJsonObject{{"body", body}});
}

Task<void> GitHub::addComment(PRRef ref, QString commitSHA, LineKey key, std::optional<LineKey> start, QString body) {
    QJsonObject payload{{"body", body}, {"commit_id", commitSHA}, {"path", key.path}, {"line", key.line}, {"side", sideName(key.side)}};
    if (start) {
        payload.insert("start_line", start->line);
        payload.insert("start_side", sideName(start->side));
    }
    co_await request("POST", QStringLiteral("/repos/%1/pulls/%2/comments").arg(ref.repoPath()).arg(ref.number), payload);
}

Task<void> GitHub::edit(QVariantMap meta, QString body) {
    const QString kind = meta.value("kind").toString(), id = meta.value("nodeID").toString();
    if (kind == QLatin1String("issueComment")) {
        co_await mutate("updateIssueComment", "UpdateIssueCommentInput", {{"id", id}, {"body", body}});
    } else if (kind == QLatin1String("reviewComment")) {
        co_await mutate("updatePullRequestReviewComment", "UpdatePullRequestReviewCommentInput", {{"pullRequestReviewCommentId", id}, {"body", body}});
    } else if (kind == QLatin1String("review")) {
        co_await mutate("updatePullRequestReview", "UpdatePullRequestReviewInput", {{"pullRequestReviewId", id}, {"body", body}});
    } else {
        co_await mutate("updatePullRequest", "UpdatePullRequestInput", {{"pullRequestId", id}, {"body", body}});
    }
}

Task<void> GitHub::remove(QVariantMap meta) {
    const QString kind = meta.value("kind").toString(), id = meta.value("nodeID").toString();
    if (kind == QLatin1String("issueComment")) {
        co_await mutate("deleteIssueComment", "DeleteIssueCommentInput", {{"id", id}});
    } else if (kind == QLatin1String("reviewComment")) {
        co_await mutate("deletePullRequestReviewComment", "DeletePullRequestReviewCommentInput", {{"id", id}});
    } else {
        throw Error(QStringLiteral("This can't be deleted."));
    }
}

Task<void> GitHub::setReaction(QString content, QVariantMap meta, bool reacted) {
    co_await mutate(reacted ? "addReaction" : "removeReaction", reacted ? "AddReactionInput" : "RemoveReactionInput",
                    {{"subjectId", meta.value("nodeID").toString()}, {"content", content}});
}

Task<void> GitHub::submitReview(PRRef ref, QString commitSHA, QString event, QString body, QList<DraftComment> drafts) {
    QJsonArray comments;
    for (const DraftComment &draft : std::as_const(drafts)) {
        QJsonObject comment{{"path", draft.key.path}, {"line", draft.key.line}, {"side", sideName(draft.key.side)}, {"body", draft.body}};
        if (draft.start) {
            comment.insert("start_line", draft.start->line);
            comment.insert("start_side", sideName(draft.start->side));
        }
        comments.append(comment);
    }
    QJsonObject payload{{"commit_id", commitSHA}, {"event", event}, {"comments", comments}};
    if (!body.isEmpty()) payload.insert("body", body);
    co_await request("POST", QStringLiteral("/repos/%1/pulls/%2/reviews").arg(ref.repoPath()).arg(ref.number), payload);
}

Task<void> GitHub::merge(QString pullRequestID, QString method, QString headSHA, QString headline, QString body, bool automatic, bool includeStack) {
    QJsonObject input{{"pullRequestId", pullRequestID}, {"mergeMethod", method}, {"expectedHeadOid", headSHA}};
    // Rebasing keeps the original commits, so there is no commit message to send.
    if (method != QLatin1String("REBASE")) {
        if (!headline.isEmpty()) input.insert("commitHeadline", headline);
        if (!body.isEmpty()) input.insert("commitBody", body);
    }
    if (automatic) {
        if (includeStack) input.insert("includeStack", true);
        co_await mutate("enablePullRequestAutoMerge", "EnablePullRequestAutoMergeInput", input);
    } else {
        co_await mutate("mergePullRequest", "MergePullRequestInput", input);
    }
}

Task<void> GitHub::disableAutoMerge(QString pullRequestID, bool includeStack) {
    QJsonObject input{{"pullRequestId", pullRequestID}};
    if (includeStack) input.insert("includeStack", true);
    co_await mutate("disablePullRequestAutoMerge", "DisablePullRequestAutoMergeInput", input);
}

Task<void> GitHub::mergeStack(PRRef ref, QString method, QString headSHA, QString headline, QString body, bool queue, bool bypass) {
    // The ordinary merge doesn't take a pull request that is in a stack. This one does, and lands the
    // unmerged pull requests below it with it, as one operation.
    // https://docs.github.com/en/rest/pulls/pulls#merge-a-pull-request-asynchronously
    QJsonObject payload{{"sha", headSHA}, {"merge_action", queue ? "merge_queue" : "direct_merge"}};
    if (!queue) {
        payload.insert("merge_method", method.toLower());
        if (method != QLatin1String("REBASE")) {
            if (!headline.isEmpty()) payload.insert("commit_title", headline);
            if (!body.isEmpty()) payload.insert("commit_message", body);
        }
        if (bypass) payload.insert("bypass_rules", true);
    }
    const QString path = QStringLiteral("/repos/%1/pulls/%2/merge-async").arg(ref.repoPath()).arg(ref.number);
    QJsonValue answer = co_await request("PUT", path, payload);
    const QString uuid = answer["details"]["uuid"].toString(answer["uuid"].toString());
    // Asked every second and a half, for up to a minute and a half.
    for (int attempt = 0; attempt < 60; ++attempt) {
        const QString status = answer["status"].toString();
        if (status == QLatin1String("failed")) {
            const QString reason = answer["details"]["message"].toString(answer["message"].toString());
            throw Error(reason.isEmpty() ? QStringLiteral("GitHub couldn't merge this stack.") : reason);
        }
        if (status != QLatin1String("pending") || uuid.isEmpty()) co_return;
        co_await sleepMs(1500);
        answer = co_await request("GET", path + u'/' + uuid);
    }
    throw Error(QStringLiteral("GitHub is still merging this stack. Reload in a moment to see how it went."));
}

Task<void> GitHub::enqueue(QString pullRequestID, QString headSHA) {
    co_await mutate("enqueuePullRequest", "EnqueuePullRequestInput", {{"pullRequestId", pullRequestID}, {"expectedHeadOid", headSHA}});
}

Task<void> GitHub::dequeue(QString entryID) {
    co_await mutate("dequeuePullRequest", "DequeuePullRequestInput", {{"id", entryID}});
}

Task<void> GitHub::updateBranch(QString pullRequestID, QString headSHA) {
    co_await mutate("updatePullRequestBranch", "UpdatePullRequestBranchInput", {{"pullRequestId", pullRequestID}, {"expectedHeadOid", headSHA}});
}

Task<void> GitHub::markReady(QString pullRequestID) {
    co_await mutate("markPullRequestReadyForReview", "MarkPullRequestReadyForReviewInput", {{"pullRequestId", pullRequestID}});
}

Task<void> GitHub::setOpen(bool open, QString pullRequestID) {
    if (open) {
        co_await mutate("reopenPullRequest", "ReopenPullRequestInput", {{"pullRequestId", pullRequestID}});
    } else {
        co_await mutate("closePullRequest", "ClosePullRequestInput", {{"pullRequestId", pullRequestID}});
    }
}

Task<void> GitHub::addIssueComment(QString pullRequestID, QString body) {
    co_await mutate("addComment", "AddCommentInput", {{"subjectId", pullRequestID}, {"body", body}});
}
