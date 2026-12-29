#include "appmodel.h"

#include "analysis.h"
#include "github.h"
#include "notifier.h"
#include "prefs.h"

#include <QClipboard>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMouseEvent>
#include <QSaveFile>
#include <QUrl>
#include <QWindow>

namespace {

constexpr int inboxRefreshSeconds = 180;

QString approvalName(Approval approval) {
    return approval == Approval::Full ? QStringLiteral("full") : approval == Approval::Mine ? QStringLiteral("mine") : QStringLiteral("none");
}

// The sidebar's rows as they were when GitHub last answered, kept so the next launch can show them at once.

QString inboxPath() { return Paths::root() + QStringLiteral("/inbox.json"); }

QJsonObject itemToJson(const InboxItem &item) {
    return {
        {"ref", item.ref.id()},
        {"title", item.title},
        {"author", item.author},
        {"avatarUrl", item.avatarUrl},
        {"isDraft", item.isDraft},
        {"updatedAt", double(item.updatedAt.toMSecsSinceEpoch())},
        {"additions", item.additions},
        {"deletions", item.deletions},
        {"changedFiles", item.changedFiles},
        {"stackPosition", item.stackPosition},
        {"stackSize", item.stackSize},
        {"state", item.state},
        {"isInMergeQueue", item.isInMergeQueue},
        {"mergedByViewer", item.mergedByViewer},
        {"approval", approvalName(item.approval)},
    };
}

std::optional<InboxItem> itemFromJson(const QJsonValue &json) {
    const auto ref = PRRef::parse(json["ref"].toString());
    if (!ref) return std::nullopt;
    InboxItem item;
    item.ref = *ref;
    item.title = json["title"].toString();
    item.author = json["author"].toString();
    item.avatarUrl = json["avatarUrl"].toString();
    item.isDraft = json["isDraft"].toBool();
    item.updatedAt = QDateTime::fromMSecsSinceEpoch(qint64(json["updatedAt"].toDouble()), QTimeZone::UTC);
    item.additions = json["additions"].toInt();
    item.deletions = json["deletions"].toInt();
    item.changedFiles = json["changedFiles"].toInt();
    item.stackPosition = json["stackPosition"].toInt();
    item.stackSize = json["stackSize"].toInt();
    item.state = json["state"].toString(QStringLiteral("OPEN"));
    item.isInMergeQueue = json["isInMergeQueue"].toBool();
    item.mergedByViewer = json["mergedByViewer"].toBool();
    const QString approval = json["approval"].toString();
    item.approval = approval == QLatin1String("full") ? Approval::Full : approval == QLatin1String("mine") ? Approval::Mine : Approval::None;
    return item;
}

QJsonArray itemsToJson(const QList<InboxItem> &items) {
    QJsonArray array;
    for (const InboxItem &item : items) array.append(itemToJson(item));
    return array;
}

QList<InboxItem> itemsFromJson(const QJsonValue &json) {
    QList<InboxItem> items;
    for (const QJsonValue value : json.toArray()) {
        if (const auto item = itemFromJson(value)) items.append(*item);
    }
    return items;
}

QJsonArray refsToJson(const QList<PRRef> &refs) {
    QJsonArray array;
    for (const PRRef &ref : refs) array.append(ref.id());
    return array;
}

QList<PRRef> refsFromJson(const QJsonArray &array) {
    QList<PRRef> refs;
    for (const QJsonValue value : array) {
        if (const auto ref = PRRef::parse(value.toString())) refs.append(*ref);
    }
    return refs;
}

} // namespace

AppModel::AppModel(QObject *parent) : QObject(parent) {
    qApp->installEventFilter(this);
    load();
    loadInbox();
    lookupTimer.setSingleShot(true);
    lookupTimer.setInterval(350); // wait for a pause in typing
    connect(&lookupTimer, &QTimer::timeout, this, [this] {
        if (const auto number = typedNumber()) lookUp(*number, lookupGeneration);
    });
    sectionTimer.setSingleShot(true);
    sectionTimer.setInterval(0);
    connect(&sectionTimer, &QTimer::timeout, this, &AppModel::rebuildSections);
    // Refresh on launch, then every few minutes for as long as the app is open.
    refreshTimer.setInterval(inboxRefreshSeconds * 1000);
    connect(&refreshTimer, &QTimer::timeout, this, &AppModel::refreshInbox);
    refreshTimer.start();
    QTimer::singleShot(0, this, &AppModel::refreshInbox);
    rebuildSections();

    // `Reviewnicorn -pr <PR URL or owner/repo#123>` opens straight to a PR.
    const QStringList arguments = QCoreApplication::arguments();
    const int flag = int(arguments.indexOf(QStringLiteral("-pr")));
    if (flag >= 0 && flag + 1 < arguments.size()) open(arguments[flag + 1]);
}

void AppModel::load() {
    QSettings &settings = Prefs::shared().settings;
    auto json = [&](const char *key) { return QJsonDocument::fromJson(settings.value(key).toString().toUtf8()); };
    recent = refsFromJson(json("recentPRs").array());
    addedToActive = refsFromJson(json("addedActivePRs").array());
    for (const QJsonValue pin : json("pinnedPRs").array()) {
        if (const auto ref = PRRef::parse(pin["ref"].toString())) pinned.append({*ref, pin["title"].toString()});
    }
    const QJsonObject stored = json("dismissedActivePRs").object();
    for (auto it = stored.begin(); it != stored.end(); ++it) {
        dismissed.insert(it.key(), QDateTime::fromMSecsSinceEpoch(qint64(it.value().toDouble()), QTimeZone::UTC));
    }
}

/// Stale while revalidate, for the sidebar: the rows from the last answer are shown from launch, and the
/// refresh that starts straight away replaces them. A fixture is its own answer, so nothing is kept for one.
void AppModel::loadInbox() {
    if (qEnvironmentVariableIsSet("REVIEWNICORN_MOCK")) return;
    QFile file(inboxPath());
    if (!file.open(QIODevice::ReadOnly)) return;
    const QJsonObject stored = QJsonDocument::fromJson(file.readAll()).object();
    reviewRequested = itemsFromJson(stored["reviewRequested"]);
    authored = itemsFromJson(stored["authored"]);
    active = itemsFromJson(stored["active"]);
    for (const InboxItem &item : itemsFromJson(stored["others"])) others.insert(item.ref, item);
    for (const QJsonValue value : stored["suppressedMerges"].toArray()) {
        if (const auto ref = PRRef::parse(value.toString())) selfMerged.insert(*ref);
    }
    auto seed = [&](const QList<InboxItem> &items) {
        for (const InboxItem &item : items) {
            if (selfMerged.contains(item.ref) || item.state == QLatin1String("MERGED") || item.state == QLatin1String("CLOSED")) continue;
            trackedPRs.insert(item.ref, TrackedPR{item.title, item.isInMergeQueue});
        }
    };
    // Only my pull requests and ones in Active get merge notifications.
    seed(authored);
    seed(active);
    auto loadTracked = [&](const QJsonValue &list, bool assumedQueued) {
        for (const QJsonValue entry : list.toArray()) {
            const auto ref = PRRef::parse(entry["ref"].toString());
            if (!ref || selfMerged.contains(*ref) || !(isAuthored(*ref) || isActive(*ref))) continue;
            auto it = trackedPRs.find(*ref);
            if (it == trackedPRs.end()) {
                trackedPRs.insert(*ref, TrackedPR{entry["title"].toString(), assumedQueued || entry["queued"].toBool()});
            } else {
                if (it->title.isEmpty()) it->title = entry["title"].toString();
                it->queued = it->queued || assumedQueued || entry["queued"].toBool();
            }
        }
    };
    loadTracked(stored["tracked"], false);
    loadTracked(stored["queued"], true); // older inbox.json
}

void AppModel::saveInbox() {
    if (qEnvironmentVariableIsSet("REVIEWNICORN_MOCK")) return;
    QDir().mkpath(Paths::root());
    QSaveFile file(inboxPath());
    if (!file.open(QIODevice::WriteOnly)) return;
    QJsonArray tracked;
    for (auto it = trackedPRs.constBegin(); it != trackedPRs.constEnd(); ++it) {
        tracked.append(QJsonObject{{"ref", it.key().id()}, {"title", it.value().title}, {"queued", it.value().queued}});
    }
    QJsonArray suppressed;
    for (const PRRef &ref : selfMerged) suppressed.append(ref.id());
    file.write(QJsonDocument(QJsonObject{
        {"reviewRequested", itemsToJson(reviewRequested)},
        {"authored", itemsToJson(authored)},
        {"active", itemsToJson(active)},
        {"others", itemsToJson(others.values())},
        {"tracked", tracked},
        {"suppressedMerges", suppressed},
    }).toJson(QJsonDocument::Compact));
    if (file.commit()) QFile::setPermissions(inboxPath(), QFileDevice::ReadOwner | QFileDevice::WriteOwner);
}

void AppModel::save() {
    QSettings &settings = Prefs::shared().settings;
    auto text = [](const QJsonDocument &document) { return QString::fromUtf8(document.toJson(QJsonDocument::Compact)); };
    QJsonArray pins;
    for (const PinnedPR &pin : std::as_const(pinned)) pins.append(QJsonObject{{"ref", pin.ref.id()}, {"title", pin.title}});
    QJsonObject dismissals;
    for (auto it = dismissed.constBegin(); it != dismissed.constEnd(); ++it) dismissals.insert(it.key(), double(it.value().toMSecsSinceEpoch()));
    settings.setValue("recentPRs", text(QJsonDocument(refsToJson(recent))));
    settings.setValue("addedActivePRs", text(QJsonDocument(refsToJson(addedToActive))));
    settings.setValue("pinnedPRs", text(QJsonDocument(pins)));
    settings.setValue("dismissedActivePRs", text(QJsonDocument(dismissals)));
}

PRStore *AppModel::store(const PRRef &ref) {
    PRStore *&slot = stores[ref];
    if (!slot) {
        slot = new PRStore(ref, this);
        // Rows that aren't in the inbox take their title and author from the loaded PR.
        connect(slot, &PRStore::detailsChanged, this, [this, slot] {
            sectionTimer.start();
            observeStore(slot);
        });
        connect(slot, &PRStore::wholeFileChanged, this, [this, slot] { wholeFileChanged(slot); });
        connect(slot, &PRStore::mergedByViewer, this, [this, slot] {
            selfMerged.insert(slot->ref);
            trackedPRs.remove(slot->ref);
            saveInbox();
        });
    }
    return slot;
}

// MARK: Lookups

std::optional<InboxItem> AppModel::inboxItem(const PRRef &ref) const {
    for (const QList<InboxItem> *list : {&active, &reviewRequested, &authored}) {
        for (const InboxItem &item : *list) {
            if (item.ref == ref) return item;
        }
    }
    return std::nullopt;
}

std::optional<InboxItem> AppModel::rowItem(const PRRef &ref) const {
    if (const auto item = inboxItem(ref)) return item;
    const auto other = others.constFind(ref);
    return other == others.constEnd() ? std::nullopt : std::optional<InboxItem>(*other);
}

bool AppModel::isPinned(const PRRef &ref) const {
    return std::any_of(pinned.begin(), pinned.end(), [&](const PinnedPR &pin) { return pin.ref == ref; });
}

bool AppModel::isActive(const PRRef &ref) const {
    return std::any_of(active.begin(), active.end(), [&](const InboxItem &item) { return item.ref == ref; });
}

bool AppModel::isAuthored(const PRRef &ref) const {
    return std::any_of(authored.begin(), authored.end(), [&](const InboxItem &item) { return item.ref == ref; });
}

bool AppModel::isMine(const PRRef &ref) const {
    if (isAuthored(ref)) return true;
    const PRStore *loaded = stores.value(ref);
    return loaded && loaded->details && loaded->details->author.login == loaded->details->viewerLogin;
}

QList<PRRef> AppModel::knownRepos() const {
    QList<PRRef> refs;
    for (const QList<InboxItem> *list : {&active, &authored, &reviewRequested}) {
        for (const InboxItem &item : *list) refs.append(item.ref);
    }
    for (const PinnedPR &pin : pinned) refs.append(pin.ref);
    refs.append(recent);
    QHash<QString, int> counts;
    QList<PRRef> order;
    for (const PRRef &ref : std::as_const(refs)) {
        if (!counts.contains(ref.repoPath())) order.append(PRRef{ref.owner, ref.repo, 0});
        counts[ref.repoPath()]++;
    }
    std::stable_sort(order.begin(), order.end(), [&](const PRRef &a, const PRRef &b) { return counts[a.repoPath()] > counts[b.repoPath()]; });
    return order;
}

// MARK: The field

QString AppModel::typedRef() const {
    const auto ref = PRRef::parse(filterText);
    return ref ? ref->id() : QString();
}

/// A bare PR number typed into the field, with or without a leading "#".
std::optional<int> AppModel::typedNumber() const {
    QString text = filterText.trimmed();
    if (text.startsWith(u'#')) text.remove(0, 1);
    if (text.isEmpty() || text.size() > 7) return std::nullopt;
    for (const QChar character : std::as_const(text)) {
        if (character < u'0' || character > u'9') return std::nullopt;
    }
    return text.toInt();
}

void AppModel::setFilter(const QString &text) {
    if (filterText == text) return;
    filterText = text;
    lookupGeneration++;
    lookedUp.clear();
    lookupStatus.clear();
    if (typedNumber()) lookupTimer.start(); else lookupTimer.stop();
    emit filterChanged();
    rebuildSections();
}

/// Fetches the typed PR number from each repository the sidebar knows about, skipping ones already listed.
Task<void> AppModel::lookUp(int number, int generation) {
    lookupStatus = QStringLiteral("Looking up #%1…").arg(number);
    emit sectionsChanged();
    QList<InboxItem> found;
    const QList<PRRef> repos = knownRepos().first(qMin(4, int(knownRepos().size())));
    for (const PRRef &repo : repos) {
        const PRRef ref{repo.owner, repo.repo, number};
        if (inboxItem(ref) || isPinned(ref) || recent.contains(ref)) continue;
        try {
            if (const auto result = co_await GitHub::shared().inboxItem(ref)) found.append(result->item);
        } catch (const std::exception &) {
        }
        if (generation != lookupGeneration) co_return;
    }
    lookedUp = found;
    lookupStatus.clear();
    rebuildSections();
}

void AppModel::openInput() {
    const QString id = typedRef();
    if (id.isEmpty()) return;
    setFilter(QString());
    open(id);
}

// MARK: Sections

void AppModel::rebuildSections() {
    const bool isReference = PRRef::parse(filterText).has_value();
    const QString query = isReference ? QString() : filterText.trimmed().toLower();
    auto matches = [&](const PRRef &ref, const QString &title, const QString &author) {
        if (query.isEmpty()) return true;
        for (const QString &field : {title, author, ref.repoPath(), QStringLiteral("#%1").arg(ref.number)}) {
            if (field.toLower().contains(query)) return true;
        }
        return false;
    };
    auto row = [&](const PRRef &ref, const std::optional<InboxItem> &item, const QString &fallbackTitle, const QString &section) {
        const PRStore *loaded = stores.value(ref);
        const User author = item ? User{item->author, item->avatarUrl} : loaded && loaded->details ? loaded->details->author : User{};
        QVariantMap map{
            {"id", ref.id()},
            {"section", section},
            {"repo", ref.repo},
            {"number", ref.number},
            {"title", item ? item->title : fallbackTitle},
            {"author", author.login},
            {"avatarUrl", author.avatarUrl},
            {"hasItem", item.has_value()},
            {"pinned", isPinned(ref)},
            {"isActive", isActive(ref)},
            {"isMine", isMine(ref)},
        };
        if (item) {
            map.insert({
                {"isDraft", item->isDraft},
                {"stackPosition", item->stackPosition},
                {"stackSize", item->stackSize},
                {"changedFiles", item->changedFiles},
                {"additions", item->additions},
                {"deletions", item->deletions},
                {"state", item->state},
                {"isInMergeQueue", item->isInMergeQueue},
                {"approval", item->state == QLatin1String("OPEN") ? approvalName(item->approval) : QStringLiteral("none")},
                {"updatedAt", item->updatedAt.toMSecsSinceEpoch()},
            });
        }
        return map;
    };
    const QString loading = isLoadingInbox ? QStringLiteral("Loading…") : !query.isEmpty() ? QStringLiteral("No matches") : QString();
    QVariantList result;
    auto add = [&](const QString &title, const QVariantList &rows, const QString &empty, bool always) {
        if (rows.isEmpty() && !always) return;
        result.append(QVariantMap{{"title", title}, {"rows", rows}, {"placeholder", rows.isEmpty() ? (loading.isEmpty() ? empty : loading) : QString()}});
    };
    auto inboxRows = [&](const QList<InboxItem> &items, const QString &section, bool skipPinned, bool skipActive) {
        QVariantList rows;
        for (const InboxItem &item : items) {
            if (skipPinned && isPinned(item.ref)) continue;
            if (skipActive && isActive(item.ref)) continue;
            if (matches(item.ref, item.title, item.author)) rows.append(row(item.ref, item, item.title, section));
        }
        return rows;
    };

    // Once opened, a looked-up PR is in Recent, which shows it instead.
    QVariantList fetched;
    for (const InboxItem &item : std::as_const(lookedUp)) {
        if (!recent.contains(item.ref)) fetched.append(row(item.ref, item, item.title, QStringLiteral("lookup")));
    }
    add(QStringLiteral("From GitHub"), fetched, QString(), false);

    // A PR appears in one section only: Active and Your pull requests win over Pinned.
    add(QStringLiteral("Active"), inboxRows(active, QStringLiteral("active"), false, false), QStringLiteral("Nothing you're involved in"), true);
    add(QStringLiteral("Your pull requests"), inboxRows(authored, QStringLiteral("authored"), false, false), QStringLiteral("No open pull requests"), true);
    QVariantList pins;
    for (const PinnedPR &pin : std::as_const(pinned)) {
        const auto item = rowItem(pin.ref);
        if (isActive(pin.ref) || isAuthored(pin.ref)) continue;
        if (matches(pin.ref, item ? item->title : pin.title, item ? item->author : QString())) pins.append(row(pin.ref, item, pin.title, QStringLiteral("pinned")));
    }
    add(QStringLiteral("Pinned"), pins, QString(), false);
    add(QStringLiteral("Review requested"), inboxRows(reviewRequested, QStringLiteral("requested"), true, true), QStringLiteral("Nothing waiting on you"), true);
    QVariantList recents;
    for (const PRRef &ref : std::as_const(recent)) {
        if (isPinned(ref) || inboxItem(ref)) continue;
        const PRStore *loaded = stores.value(ref);
        const QString title = loaded && loaded->details ? loaded->details->title : QString();
        if (matches(ref, title, QString())) recents.append(row(ref, rowItem(ref), title.isEmpty() ? ref.id() : title, QStringLiteral("recent")));
    }
    add(QStringLiteral("Recent"), recents, QString(), false);

    sections = result;
    emit sectionsChanged();
}

// MARK: Selection

void AppModel::open(QString id) {
    const auto ref = PRRef::parse(id);
    if (!ref || selected == ref) return;
    // Dev aid: these put the diff in front from the start, for window snapshots.
    const bool filesFirst = qEnvironmentVariableIsSet("REVIEWNICORN_DEBUG_EXPAND") || qEnvironmentVariableIsSet("REVIEWNICORN_DEBUG_FILES");
    // Opening a PR always starts on its conversation; only Back and Forward return to the tab it was left on.
    show(*ref, filesFirst ? QStringLiteral("files") : QStringLiteral("conversation"));
    visit();
}

void AppModel::openFromClipboard() {
    const QString text = QGuiApplication::clipboard()->text().trimmed();
    if (text.isEmpty()) return;
    const auto ref = PRRef::parse(text);
    if (!ref) return;
    open(ref->id());
}

void AppModel::setTab(const QString &tab) {
    if (!selected || tab == currentTab) return;
    show(*selected, tab);
    visit();
}

void AppModel::show(const PRRef &ref, const QString &tab, const QString &wholeFile) {
    showing = true;
    const bool other = selected != ref;
    // The whole-file view belongs to the step being left; it doesn't wait open behind another PR.
    if (other && selected) {
        if (PRStore *leaving = store(*selected); !leaving->wholeFilePath().isEmpty()) leaving->closeWholeFile();
    }
    selected = ref;
    PRStore *entering = store(ref);
    if (other) {
        noteOpened(ref);
        entering->loadIfNeeded();
    }
    if (currentTab != tab) {
        currentTab = tab;
        emit tabChanged();
    }
    if (other) {
        emit selectionChanged();
        rebuildSections();
    }
    if (entering->wholeFilePath() != wholeFile) {
        if (wholeFile.isEmpty()) entering->closeWholeFile(); else entering->showWholeFile(wholeFile);
    }
    showing = false;
}

void AppModel::observeItem(const InboxItem &item, QSet<PRRef> *present) {
    if (present) present->insert(item.ref);
    const QString state = item.state.isEmpty() ? QStringLiteral("OPEN") : item.state;
    if (state == QLatin1String("MERGED")) {
        const bool suppressed = selfMerged.contains(item.ref);
        if (const auto found = trackedPRs.constFind(item.ref); found != trackedPRs.constEnd()) {
            const TrackedPR entry = *found;
            const bool self = suppressed || (!entry.queued && item.mergedByViewer);
            const QString title = item.title.isEmpty() ? entry.title : item.title;
            trackedPRs.remove(item.ref);
            selfMerged.remove(item.ref);
            if (!self) notifyMerged(item.ref, title, entry.queued);
        } else {
            selfMerged.remove(item.ref);
        }
    } else if (state == QLatin1String("CLOSED")) {
        trackedPRs.remove(item.ref);
        selfMerged.remove(item.ref);
    } else if (state == QLatin1String("OPEN")) {
        const bool eligible = isMine(item.ref) || isActive(item.ref);
        if (eligible && !selfMerged.contains(item.ref)) {
            auto &entry = trackedPRs[item.ref];
            if (!item.title.isEmpty()) entry.title = item.title;
            entry.queued = item.isInMergeQueue;
        } else if (!eligible) {
            trackedPRs.remove(item.ref);
        }
    }
}

void AppModel::observeStore(PRStore *store) {
    if (!store || !store->details) return;
    const PRDetails &details = *store->details;
    const PRRef &ref = store->ref;
    bool changed = false;
    if (details.state == QLatin1String("MERGED")) {
        const bool suppressed = selfMerged.contains(ref);
        if (const auto found = trackedPRs.constFind(ref); found != trackedPRs.constEnd()) {
            const TrackedPR entry = *found;
            const bool self = suppressed || (!entry.queued && details.mergedByViewer);
            const QString title = details.title.isEmpty() ? entry.title : details.title;
            trackedPRs.remove(ref);
            selfMerged.remove(ref);
            changed = true;
            if (!self) notifyMerged(ref, title, entry.queued);
        } else if (selfMerged.remove(ref)) {
            changed = true;
        }
    } else if (details.state == QLatin1String("CLOSED")) {
        const bool removedTracked = trackedPRs.remove(ref);
        const bool removedSelf = selfMerged.remove(ref);
        changed = changed || removedTracked || removedSelf;
    } else {
        const bool eligible = isMine(ref) || isActive(ref);
        if (eligible && !selfMerged.contains(ref)) {
            auto &entry = trackedPRs[ref];
            if (entry.title != details.title || entry.queued != details.isInMergeQueue) changed = true;
            entry.title = details.title;
            entry.queued = details.isInMergeQueue;
        } else if (!eligible) {
            changed = trackedPRs.remove(ref) || changed;
        }
    }
    if (changed) saveInbox();
}

void AppModel::notifyMerged(const PRRef &ref, const QString &title, bool queued) {
    if (!Prefs::shared().notifyQueuedMerge()) return;
    const QString name = title.trimmed().isEmpty() ? ref.id() : QStringLiteral("%1 — %2").arg(ref.id(), title.trimmed());
    Notifier::show(queued ? QStringLiteral("Queued pull request merged") : QStringLiteral("Pull request merged"), name);
}

void AppModel::visit() {
    if (!selected) return;
    const Visit here{*selected, currentTab, store(*selected)->wholeFilePath()};
    if (historyAt >= 0 && history[historyAt] == here) return;
    history.resize(historyAt + 1);
    history.append(here);
    if (history.size() > 200) history.removeFirst();
    historyAt = history.size() - 1;
    emit historyChanged();
}

void AppModel::wholeFileChanged(PRStore *changed) {
    if (showing || !selected || changed != store(*selected)) return;
    if (!changed->wholeFilePath().isEmpty()) {
        visit();
        return;
    }
    // Closed by hand: that is going back to where it was opened from, so Forward opens it again.
    const Visit here{*selected, currentTab, QString()};
    if (historyAt > 0 && history[historyAt - 1] == here) {
        historyAt--;
    } else if (historyAt >= 0) {
        history[historyAt] = here;
    }
    emit historyChanged();
}

void AppModel::go(int steps) {
    const qsizetype target = historyAt + steps;
    if (target < 0 || target >= history.size()) return;
    historyAt = target;
    const Visit there = history[target];
    show(there.ref, there.tab, there.wholeFile);
    emit historyChanged();
}

bool AppModel::eventFilter(QObject *watched, QEvent *event) {
    if (event->type() != QEvent::MouseButtonPress || !qobject_cast<QWindow *>(watched)) return false;
    const Qt::MouseButton button = static_cast<QMouseEvent *>(event)->button();
    if (button != Qt::BackButton && button != Qt::ForwardButton) return false;
    go(button == Qt::BackButton ? -1 : 1);
    return true;
}

/// Selecting a PR that isn't in any other section adds it to Recent.
void AppModel::noteOpened(const PRRef &ref) {
    if (inboxItem(ref) || isPinned(ref)) return;
    recent.removeAll(ref);
    recent.prepend(ref);
    if (recent.size() > 15) recent.resize(15);
    save();
    loadOthers();
}

void AppModel::beginFind() {
    if (PRStore *open = currentStore()) open->beginFind();
}

void AppModel::findStep(int delta) {
    if (PRStore *open = currentStore()) open->findStep(delta);
}

void AppModel::removeRecent(QString id) {
    if (const auto ref = PRRef::parse(id)) recent.removeAll(*ref);
    save();
    rebuildSections();
}

void AppModel::showDataFolder() {
    QDir().mkpath(Paths::root());
    QDesktopServices::openUrl(QUrl::fromLocalFile(Paths::root()));
}

// MARK: Pinning

void AppModel::togglePin(QString id) {
    const auto ref = PRRef::parse(id);
    if (!ref) return;
    if (isPinned(*ref)) {
        pinned.removeIf([&](const PinnedPR &pin) { return pin.ref == *ref; });
    } else {
        const auto item = inboxItem(*ref);
        const PRStore *loaded = stores.value(*ref);
        pinned.append({*ref, item ? item->title : loaded && loaded->details ? loaded->details->title : ref->id()});
    }
    save();
    rebuildSections();
}

// MARK: Active

void AppModel::dismissFromActive(QString id) {
    const auto ref = PRRef::parse(id);
    if (!ref) return;
    dismissed.insert(ref->id(), QDateTime::currentDateTimeUtc());
    addedToActive.removeAll(*ref);
    active.removeIf([&](const InboxItem &item) { return item.ref == *ref; });
    if (!isMine(*ref)) trackedPRs.remove(*ref);
    save();
    rebuildSections();
}

void AppModel::addToActive(QString id) {
    const auto ref = PRRef::parse(id);
    if (!ref || isActive(*ref)) return;
    dismissed.remove(ref->id());
    if (!addedToActive.contains(*ref)) addedToActive.append(*ref);
    save();
    if (const auto item = inboxItem(*ref)) {
        active.prepend(*item);
        rebuildSections();
    } else {
        fetchForActive(*ref);
    }
}

Task<void> AppModel::fetchForActive(PRRef ref) {
    std::optional<GitHub::Lookup> result;
    try {
        result = co_await GitHub::shared().inboxItem(ref);
    } catch (const std::exception &) {
        co_return;
    }
    if (!result || !result->isOpen || !addedToActive.contains(ref) || isActive(ref)) co_return;
    active.prepend(result->item);
    rebuildSections();
}

/// Open PRs by other people that the viewer is involved in: mentioned, assigned, commented on, reviewed,
/// or asked by name to review. Dismissed ones are left out until there is newer involvement.
Task<QList<InboxItem>> AppModel::loadActive() {
    GitHub &github = GitHub::shared();
    auto query = [](const char *filter) {
        return QStringLiteral("is:open is:pr %1 -author:@me archived:false sort:updated-desc").arg(QLatin1String(filter));
    };
    auto involves = github.search(query("involves:@me"));
    auto reviewed = github.search(query("reviewed-by:@me"));
    auto requested = github.search(query("user-review-requested:@me"));
    QHash<PRRef, InboxItem> merged;
    for (const InboxItem &item : co_await involves) merged.insert(item.ref, item);
    for (const InboxItem &item : co_await reviewed) merged.insert(item.ref, item);
    for (const InboxItem &item : co_await requested) merged.insert(item.ref, item);
    QList<InboxItem> candidates = merged.values();
    auto newestFirst = [](const InboxItem &a, const InboxItem &b) { return a.updatedAt > b.updatedAt; };
    std::sort(candidates.begin(), candidates.end(), newestFirst);

    // A dismissal only matters while the PR is still a candidate; closed and merged PRs drop out.
    // Approving counts like a dismissal: it is usually the last thing to do with the PR, so it stays out
    // of Active until there is newer activity involving the viewer.
    QSet<QString> candidateIDs;
    for (const InboxItem &item : std::as_const(candidates)) candidateIDs.insert(item.ref.id());
    dismissed.removeIf([&](const std::pair<const QString &, QDateTime &> &entry) { return !candidateIDs.contains(entry.first); });
    QHash<QString, QDateTime> hidden;
    for (auto it = dismissed.constBegin(); it != dismissed.constEnd(); ++it) hidden.insert(it.key(), it.value());
    for (const InboxItem &item : std::as_const(candidates)) {
        if (!item.viewerApprovedAt.isValid()) continue;
        const auto existing = hidden.constFind(item.ref.id());
        if (existing == hidden.constEnd() || *existing < item.viewerApprovedAt) hidden.insert(item.ref.id(), item.viewerApprovedAt);
    }
    QList<InboxItem> toCheck;
    for (const InboxItem &item : std::as_const(candidates)) {
        if (hidden.contains(item.ref.id())) toCheck.append(item);
    }
    if (!toCheck.isEmpty()) {
        const QString viewer = co_await github.viewerLogin();
        for (const InboxItem &item : std::as_const(toCheck)) {
            std::optional<QDateTime> involvement;
            try {
                involvement = co_await github.lastInvolvement(item.ref, viewer);
            } catch (const std::exception &) {
                continue;
            }
            const auto hiddenAt = hidden.constFind(item.ref.id());
            if (involvement && hiddenAt != hidden.constEnd() && *involvement > *hiddenAt) {
                hidden.remove(item.ref.id());
                dismissed.remove(item.ref.id());
            }
        }
    }
    QList<InboxItem> items;
    for (const InboxItem &item : std::as_const(candidates)) {
        if (!hidden.contains(item.ref.id())) items.append(item);
    }

    // PRs added by hand that the searches didn't return: fetch them, and drop any that have closed.
    const QList<PRRef> added = addedToActive;
    for (const PRRef &ref : added) {
        if (std::any_of(items.begin(), items.end(), [&](const InboxItem &item) { return item.ref == ref; })) continue;
        std::optional<GitHub::Lookup> result;
        try {
            result = co_await github.inboxItem(ref);
        } catch (const std::exception &) {
            continue;
        }
        if (!result) continue;
        if (result->isOpen) items.append(result->item); else addedToActive.removeAll(ref);
    }
    std::sort(items.begin(), items.end(), newestFirst);
    co_return items;
}

/// Fetches rows for the pinned and recent PRs that aren't in the inbox.
Task<void> AppModel::loadOthers() {
    QSet<PRRef> refs;
    for (const PinnedPR &pin : std::as_const(pinned)) refs.insert(pin.ref);
    for (const PRRef &ref : std::as_const(recent)) refs.insert(ref);
    refs.removeIf([&](const PRRef &ref) { return inboxItem(ref).has_value(); });
    QHash<PRRef, InboxItem> fetched;
    for (const PRRef &ref : std::as_const(refs)) {
        try {
            if (const auto result = co_await GitHub::shared().inboxItem(ref)) fetched.insert(ref, result->item);
        } catch (const std::exception &) {
        }
    }
    // Keep what was known about a PR whose fetch failed this time.
    others.removeIf([&](const std::pair<const PRRef &, InboxItem &> &entry) { return !refs.contains(entry.first); });
    others.insert(fetched);
    for (PinnedPR &pin : pinned) {
        if (const auto other = others.constFind(pin.ref); other != others.constEnd()) pin.title = other->title;
    }
    rebuildSections();
}

void AppModel::refreshInbox() {
    // The timer and the refresh button can coincide; one refresh at a time is enough.
    if (!isLoadingInbox) refresh();
}

Task<void> AppModel::refresh() {
    isLoadingInbox = true;
    emit inboxChanged();
    rebuildSections();
    // The open PR refreshes along with the list, so it doesn't go on showing a state the list has moved past.
    if (PRStore *open = currentStore()) open->reloadIfLoaded();
    QString failure;
    try {
        GitHub &github = GitHub::shared();
        auto requested = github.search(QStringLiteral("is:open is:pr review-requested:@me archived:false sort:updated-desc"));
        auto mine = github.search(QStringLiteral("is:open is:pr author:@me archived:false sort:updated-desc"));
        auto involved = loadActive();
        const QList<InboxItem> requestedItems = co_await requested;
        const QList<InboxItem> mineItems = co_await mine;
        const QList<InboxItem> activeItems = co_await involved;
        reviewRequested = requestedItems;
        authored = mineItems;
        active = activeItems;
        // Keep stored titles of pinned PRs current.
        for (PinnedPR &pin : pinned) {
            if (const auto item = inboxItem(pin.ref)) pin.title = item->title;
        }
        co_await loadOthers();
        QSet<PRRef> present;
        for (const InboxItem &item : std::as_const(reviewRequested)) observeItem(item, &present);
        for (const InboxItem &item : std::as_const(authored)) observeItem(item, &present);
        for (const InboxItem &item : std::as_const(active)) observeItem(item, &present);
        for (const InboxItem &item : std::as_const(others)) observeItem(item, &present);
        // A merged PR drops out of the open searches; ask about the tracked ones that vanished.
        const QList<PRRef> tracked = trackedPRs.keys();
        for (const PRRef &ref : tracked) {
            if (present.contains(ref) || !trackedPRs.contains(ref)) continue;
            try {
                if (const auto result = co_await GitHub::shared().inboxItem(ref)) {
                    observeItem(result->item, nullptr);
                } else {
                    trackedPRs.remove(ref);
                    selfMerged.remove(ref);
                }
            } catch (const std::exception &) {
            }
        }
        save();
        saveInbox();
    } catch (const std::exception &error) {
        failure = describe(error);
    }
    inboxError = failure;
    isLoadingInbox = false;
    emit inboxChanged();
    rebuildSections();
}
