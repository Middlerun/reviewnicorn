#include "repomanager.h"

#include "analysis.h"
#include "shell.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>

#include <memory>

namespace {

/// A path built from a pull request reference must stay inside the app's data folder.
QString containedPath(const QString &root, const QString &path) {
    const QString cleanRoot = QDir::cleanPath(root);
    const QString cleanPath = QDir::cleanPath(path);
    if (cleanPath == cleanRoot || !cleanPath.startsWith(cleanRoot + u'/')) {
        throw Error(QStringLiteral("Invalid pull request reference."));
    }
    return cleanPath;
}

/// Removes symlinks in the checkout that point outside it, so file-reading tools cannot be led out of
/// the working directory by a symlink committed to the pull request.
void removeEscapingSymlinks(const QString &worktree) {
    const QString root = QFileInfo(worktree).canonicalFilePath();
    if (root.isEmpty()) return;
    QStringList remove;
    QDirIterator it(worktree, QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        const QFileInfo info(path);
        if (!info.isSymLink()) continue;
        const QString target = info.canonicalFilePath();
        if (target.isEmpty() || !target.startsWith(root + u'/')) remove.append(path);
    }
    for (const QString &path : std::as_const(remove)) QFile::remove(path);
}

Task<QString> prepare(PRRef ref, QString headSHA, std::function<void(QString)> status, CancelToken cancel) {
    if (!ref.valid()) throw Error(QStringLiteral("Invalid pull request reference."));
    const QString root = Paths::root();
    const QString repoDir = containedPath(root, QStringLiteral("%1/repos/%2/%3.git").arg(root, ref.owner, ref.repo));
    const QString worktree = containedPath(root, QStringLiteral("%1/worktrees/%2/%3/pr-%4").arg(root, ref.owner, ref.repo).arg(ref.number));
    // Use gh's token for HTTPS auth regardless of the user's own git credential setup. Git runs the
    // helper through a shell, which wants forward slashes on every platform.
    const QString gh = QDir::fromNativeSeparators(Shell::locate(QStringLiteral("gh")));
    const QStringList auth{"-c", "credential.helper=", "-c", QStringLiteral("credential.helper=!\"%1\" auth git-credential").arg(gh)};

    if (!QFileInfo::exists(repoDir + QStringLiteral("/HEAD"))) {
        status(QStringLiteral("Cloning %1…").arg(ref.repoPath()));
        const QString partial = repoDir + QStringLiteral(".partial");
        QDir(partial).removeRecursively();
        QDir(repoDir).removeRecursively();
        QDir().mkpath(QFileInfo(repoDir).absolutePath());
        co_await Shell::check("git", auth + QStringList{"clone", "--bare", "--filter=blob:none",
                                                        QStringLiteral("https://github.com/%1.git").arg(ref.repoPath()), partial},
                              {}, {}, cancel);
        if (!QDir().rename(partial, repoDir)) throw Error(QStringLiteral("Couldn't move the clone of %1 into place.").arg(ref.repoPath()));
    }

    status(QStringLiteral("Fetching PR #%1…").arg(ref.number));
    const QString localRef = QStringLiteral("refs/reviewnicorn/pr-%1").arg(ref.number);
    co_await Shell::check("git", auth + QStringList{"fetch", "--filter=blob:none", "origin",
                                                    QStringLiteral("+refs/pull/%1/head:%2").arg(ref.number).arg(localRef)},
                          repoDir, {}, cancel);
    static const QRegularExpression shaPattern(QStringLiteral("^[0-9a-fA-F]{7,64}$"));
    const bool headIsSha = shaPattern.match(headSHA).hasMatch();
    ShellResult hasHead{-1, {}, {}};
    if (headIsSha) {
        hasHead = co_await Shell::run("git", {"cat-file", "-e", headSHA + QStringLiteral("^{commit}")}, repoDir, {}, cancel);
    }
    const QString target = headIsSha && hasHead.status == 0 ? headSHA : localRef;

    status(QStringLiteral("Checking out PR #%1…").arg(ref.number));
    if (QFileInfo::exists(worktree + QStringLiteral("/.git"))) {
        co_await Shell::check("git", auth + QStringList{"checkout", "--detach", "--force", target}, worktree, {}, cancel);
    } else {
        QDir(worktree).removeRecursively();
        QDir().mkpath(QFileInfo(worktree).absolutePath());
        co_await Shell::check("git", auth + QStringList{"worktree", "prune"}, repoDir, {}, cancel);
        co_await Shell::check("git", auth + QStringList{"worktree", "add", "--detach", "--force", worktree, target}, repoDir, {}, cancel);
    }
    removeEscapingSymlinks(worktree);
    co_return worktree;
}

} // namespace

Task<QString> RepoManager::worktree(PRRef ref, QString headSHA, std::function<void(QString)> status, CancelToken cancel) {
    static QHash<QString, std::shared_ptr<AsyncLock>> locks;
    auto &slot = locks[ref.repoPath()];
    if (!slot) slot = std::make_shared<AsyncLock>();
    const std::shared_ptr<AsyncLock> lock = slot;

    co_await lock->acquire();
    std::exception_ptr failure;
    QString path;
    try {
        cancel.check();
        path = co_await prepare(ref, headSHA, status, cancel);
    } catch (...) {
        failure = std::current_exception();
    }
    lock->release();
    if (failure) std::rethrow_exception(failure);
    co_return path;
}
