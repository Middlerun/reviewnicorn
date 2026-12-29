#pragma once

#include "task.h"

#include <QProcessEnvironment>
#include <QStringList>

struct ShellResult {
    /// The exit code, or -1 if the process crashed or was killed.
    int status = 0;
    QByteArray out;
    QString err;

    QString text() const { return QString::fromUtf8(out); }
};

/// Runs the command-line tools the app depends on: `gh`, `git` and `claude`.
namespace Shell {

/// Directories searched for a tool that isn't on the PATH. An app started from a launcher or file
/// manager often doesn't get the PATH a terminal would.
QStringList searchDirs();

/// The full path of a tool, or throws an `Error` saying where it was looked for.
QString locate(const QString &tool);

QProcessEnvironment environment();

/// Runs a tool to completion. Throws only if the process can't be launched; check `status` yourself,
/// or use `check` to throw on a non-zero exit. Cancelling kills the process. An empty environment uses
/// `environment()`, the usual sanitised PATH setup.
Task<ShellResult> run(QString tool, QStringList args, QString cwd = {}, QByteArray input = {}, CancelToken cancel = {},
                      QProcessEnvironment environment = {});

/// Like `run`, but a non-zero exit throws an `Error` carrying what the tool printed.
Task<ShellResult> check(QString tool, QStringList args, QString cwd = {}, QByteArray input = {}, CancelToken cancel = {});

}
