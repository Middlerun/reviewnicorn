#pragma once

#include "models.h"
#include "prstore.h"
#include "task.h"

#include <QObject>
#include <QTimer>

/// App-wide state: the sidebar sections (Active, Your pull requests, Pinned, Review requested, Recent),
/// the selection, and one `PRStore` per opened PR. The inbox comes from GitHub search queries and
/// refreshes every few minutes.
class AppModel : public QObject {
    Q_OBJECT
    /// What is typed in the sidebar's field: a filter, a PR number to look up, or a PR reference to open.
    Q_PROPERTY(QString filter READ filter WRITE setFilter NOTIFY filterChanged)
    /// The pull request the field's text names, as `owner/repo#123`, or empty.
    Q_PROPERTY(QString typedRef READ typedRef NOTIFY filterChanged)
    /// Sidebar sections in display order, each `{title, rows, placeholder}`.
    Q_PROPERTY(QVariantList sections MEMBER sections NOTIFY sectionsChanged)
    /// Set while a typed PR number is being looked up on GitHub.
    Q_PROPERTY(QString lookupStatus MEMBER lookupStatus NOTIFY sectionsChanged)
    Q_PROPERTY(QString inboxError MEMBER inboxError NOTIFY inboxChanged)
    Q_PROPERTY(bool isLoadingInbox MEMBER isLoadingInbox NOTIFY inboxChanged)
    /// The open PR, as `owner/repo#123`, or empty.
    Q_PROPERTY(QString selection READ selection NOTIFY selectionChanged)
    Q_PROPERTY(PRStore *store READ currentStore NOTIFY selectionChanged)
    /// Which tab of the open PR is showing: "conversation" or "files".
    Q_PROPERTY(QString tab READ tab WRITE setTab NOTIFY tabChanged)
    // Whether there is anywhere to go with the back and forward buttons.
    Q_PROPERTY(bool canGoBack READ canGoBack NOTIFY historyChanged)
    Q_PROPERTY(bool canGoForward READ canGoForward NOTIFY historyChanged)
    // Where the open PR stands in the sidebar.
    Q_PROPERTY(bool selectionPinned READ selectionPinned NOTIFY sectionsChanged)
    Q_PROPERTY(bool selectionActive READ selectionActive NOTIFY sectionsChanged)
    Q_PROPERTY(bool selectionMine READ selectionMine NOTIFY sectionsChanged)

public:
    explicit AppModel(QObject *parent = nullptr);

    QString filter() const { return filterText; }
    void setFilter(const QString &text);
    QString typedRef() const;
    QString selection() const { return selected ? selected->id() : QString(); }
    PRStore *currentStore() { return selected ? store(*selected) : nullptr; }
    PRStore *store(const PRRef &ref);
    bool selectionPinned() const { return selected && isPinned(*selected); }
    bool selectionActive() const { return selected && isActive(*selected); }
    bool selectionMine() const { return selected && isMine(*selected); }

    QString tab() const { return currentTab; }
    void setTab(const QString &tab);
    bool canGoBack() const { return historyAt > 0; }
    bool canGoForward() const { return historyAt + 1 < history.size(); }

    Q_INVOKABLE void open(QString id);
    /// Opens the pull request named by the text currently on the clipboard, if it names one.
    Q_INVOKABLE void openFromClipboard();
    /// Whether a web address is a pull request's, which `open` can show here instead of in the browser.
    Q_INVOKABLE bool isPullRequestLink(QString link) const { return link.startsWith(QLatin1String("http")) && PRRef::parse(link).has_value(); }
    /// Back and forward through the tabs of pull requests that have been looked at, like a browser's
    /// history: switching tab or pull request adds a step, and so does opening a file in the whole-file
    /// view. Closing that view is a step back, not a new step.
    Q_INVOKABLE void goBack() { go(-1); }
    Q_INVOKABLE void goForward() { go(1); }
    /// Opens the pull request named in the field, if it names one.
    Q_INVOKABLE void openInput();
    Q_INVOKABLE void refreshInbox();
    Q_INVOKABLE void togglePin(QString id);
    Q_INVOKABLE void dismissFromActive(QString id);
    Q_INVOKABLE void addToActive(QString id);
    Q_INVOKABLE void removeRecent(QString id);
    /// Shows the find bar for the open PR and puts the cursor in it.
    Q_INVOKABLE void beginFind();
    Q_INVOKABLE void findStep(int delta);
    /// Opens the folder holding the app's clones and caches in the file manager.
    Q_INVOKABLE void showDataFolder();

signals:
    void filterChanged();
    void sectionsChanged();
    void inboxChanged();
    void selectionChanged();
    void tabChanged();
    void historyChanged();

protected:
    /// The mouse's back and forward buttons, wherever in a window they are pressed.
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    /// One step of the history: a tab of a pull request, and the file open in the whole-file view if any.
    struct Visit {
        PRRef ref;
        QString tab;
        QString wholeFile;
        bool operator==(const Visit &) const = default;
    };
    /// Puts a tab of a pull request on screen, without touching the history.
    void show(const PRRef &ref, const QString &tab, const QString &wholeFile = {});
    /// The whole-file view of the open PR was opened or closed.
    void wholeFileChanged(PRStore *store);
    /// Set while `show` is putting a step on screen, so the changes it makes aren't taken for new steps.
    bool showing = false;
    /// Adds what is on screen to the history, dropping any steps forward of here.
    void visit();
    void go(int steps);
    QList<Visit> history;
    qsizetype historyAt = -1;
    QString currentTab;
    struct PinnedPR {
        PRRef ref;
        QString title;
    };

    Task<void> refresh();
    Task<QList<InboxItem>> loadActive();
    Task<void> loadOthers();
    Task<void> fetchForActive(PRRef ref);
    Task<void> lookUp(int number, int generation);
    void noteOpened(const PRRef &ref);
    /// Tracks my/Active PRs while open, and notifies when one turns up merged by someone else.
    void observeItem(const InboxItem &item, QSet<PRRef> *present);
    void observeStore(PRStore *store);
    void notifyMerged(const PRRef &ref, const QString &title, bool queued);
    std::optional<InboxItem> inboxItem(const PRRef &ref) const;
    /// What a sidebar row shows for a PR: its inbox entry, or failing that one fetched for it alone.
    std::optional<InboxItem> rowItem(const PRRef &ref) const;
    bool isPinned(const PRRef &ref) const;
    bool isActive(const PRRef &ref) const;
    bool isAuthored(const PRRef &ref) const;
    /// Whether the viewer wrote this PR; their own PRs have their own section and can't be made Active.
    bool isMine(const PRRef &ref) const;
    /// Repositories seen anywhere in the sidebar, most common first.
    QList<PRRef> knownRepos() const;
    std::optional<int> typedNumber() const;
    void rebuildSections();
    void load();
    void save();
    void loadInbox();
    void saveInbox();

    QString filterText;
    QVariantList sections;
    QString lookupStatus;
    QList<InboxItem> lookedUp;
    int lookupGeneration = 0;
    QTimer lookupTimer;
    QTimer refreshTimer;
    QTimer sectionTimer;

    QList<InboxItem> reviewRequested;
    QList<InboxItem> authored;
    /// Other people's open PRs the viewer is involved in, minus the ones dismissed.
    QList<InboxItem> active;
    /// PRs dismissed from Active, with when. A PR returns to Active on involvement later than that.
    QHash<QString, QDateTime> dismissed;
    /// PRs put in Active by hand. They stay until dismissed, merged or closed.
    QList<PRRef> addedToActive;
    QList<PinnedPR> pinned;
    QList<PRRef> recent;
    /// Rows for pinned and recent PRs that the inbox searches don't return, such as merged ones.
    QHash<PRRef, InboxItem> others;
    struct TrackedPR {
        QString title;
        bool queued = false;
    };
    /// My/Active PRs seen open, kept until they merge or close, so a merge can be noticed.
    QHash<PRRef, TrackedPR> trackedPRs;
    /// PRs the viewer merged directly; kept across a restart until the merged state is seen.
    QSet<PRRef> selfMerged;
    std::optional<PRRef> selected;
    QString inboxError;
    bool isLoadingInbox = false;
    QHash<PRRef, PRStore *> stores;
};
