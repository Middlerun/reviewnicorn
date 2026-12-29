#include "shell.h"

#include <QDir>
#include <QHash>
#include <QPointer>
#include <QProcess>
#include <QStandardPaths>

QStringList Shell::searchDirs() {
    const QString home = QDir::homePath();
#ifdef Q_OS_WIN
    const QString local = QDir::fromNativeSeparators(qEnvironmentVariable("LOCALAPPDATA"));
    const QString programs = QDir::fromNativeSeparators(qEnvironmentVariable("ProgramFiles", "C:/Program Files"));
    return {
        home + "/.local/bin", home + "/.claude/local", home + "/.bun/bin", home + "/scoop/shims",
        home + "/AppData/Roaming/npm", local + "/Programs/Git/cmd", local + "/Microsoft/WinGet/Links",
        programs + "/GitHub CLI", programs + "/Git/cmd",
    };
#else
    return {
        "/opt/homebrew/bin", "/usr/local/bin", home + "/.local/bin", home + "/.claude/local", home + "/.proto/shims",
        home + "/.bun/bin", "/home/linuxbrew/.linuxbrew/bin", "/usr/bin", "/bin", "/usr/sbin", "/sbin",
    };
#endif
}

QString Shell::locate(const QString &tool) {
    static QHash<QString, QString> cache;
    if (const auto hit = cache.constFind(tool); hit != cache.constEnd()) return *hit;
    // The PATH the app was started with comes first, then the usual places.
    QString path = QStandardPaths::findExecutable(tool);
    if (path.isEmpty()) path = QStandardPaths::findExecutable(tool, searchDirs());
    if (path.isEmpty()) {
        throw Error(QStringLiteral("Couldn't find `%1`. Install it and make sure it's on your PATH, or in one of: %2.")
                        .arg(tool, searchDirs().first(4).join(QStringLiteral(", "))));
    }
    cache.insert(tool, path);
    return path;
}

QProcessEnvironment Shell::environment() {
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    QStringList path = env.value(QStringLiteral("PATH")).split(QDir::listSeparator(), Qt::SkipEmptyParts);
    for (const QString &dir : searchDirs()) {
        const QString native = QDir::toNativeSeparators(dir);
        if (!path.contains(native)) path.append(native);
    }
    env.insert(QStringLiteral("PATH"), path.join(QDir::listSeparator()));
    env.insert(QStringLiteral("GIT_TERMINAL_PROMPT"), QStringLiteral("0"));
    return env;
}

Task<ShellResult> Shell::run(QString tool, QStringList args, QString cwd, QByteArray input, CancelToken cancel,
                             QProcessEnvironment environmentOverride) {
    cancel.check();
    const QString exe = QDir::isAbsolutePath(tool) ? tool : locate(tool);
    auto *process = new QProcess;
    process->setProgram(exe);
    process->setArguments(args);
    process->setProcessEnvironment(environmentOverride.isEmpty() ? environment() : environmentOverride);
    if (!cwd.isEmpty()) process->setWorkingDirectory(cwd);

    // -2 stands for a process that never started.
    Future<int> done;
    QObject::connect(process, &QProcess::finished, process, [done](int code, QProcess::ExitStatus status) {
        done.resolve(status == QProcess::NormalExit ? code : -1);
    });
    QObject::connect(process, &QProcess::errorOccurred, process, [done](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) done.resolve(-2);
    });
    cancel.onCancel([guard = QPointer<QProcess>(process)] {
        if (guard && guard->state() != QProcess::NotRunning) guard->kill();
    });

    process->start();
    if (!input.isEmpty()) process->write(input);
    process->closeWriteChannel();

    const int status = co_await done;
    ShellResult result{status, process->readAllStandardOutput(), QString::fromUtf8(process->readAllStandardError())};
    const QString failure = process->errorString();
    process->deleteLater();
    if (status == -2) throw Error(QStringLiteral("Couldn't launch %1: %2").arg(tool, failure));
    co_return result;
}

Task<ShellResult> Shell::check(QString tool, QStringList args, QString cwd, QByteArray input, CancelToken cancel) {
    ShellResult result = co_await run(tool, args, cwd, input, cancel);
    cancel.check();
    if (result.status != 0) {
        const QString detail = result.err.trimmed();
        const QString fallback = result.text().trimmed();
        throw Error(QStringLiteral("%1 %2 failed: %3").arg(tool, args.value(0), detail.isEmpty() ? fallback.left(500) : detail.right(800)));
    }
    co_return result;
}
