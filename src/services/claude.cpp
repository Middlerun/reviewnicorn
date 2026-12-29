#include "claude.h"

#include "prompts.h"
#include "shell.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QProcessEnvironment>

#include <memory>

namespace {

QStringList arguments(const QString &systemPrompt, const QString &schema, const QString &model) {
    QStringList args{
        // --restricted ignores user, project and local settings and confines file tools to the working
        // directory. --safe-mode disables CLAUDE.md, hooks, plugins, custom commands and other
        // repository-provided customisations so untrusted PR files cannot steer the run.
        "-p", "--restricted", "--safe-mode", "--strict-mcp-config", "--no-session-persistence",
        "--tools", "Read,Grep,Glob", "--allowedTools", "Read,Grep,Glob",
        "--system-prompt", systemPrompt, "--output-format", "json",
    };
    if (!schema.isEmpty()) args << "--json-schema" << schema;
    if (!model.isEmpty()) args << "--model" << model;
    return args;
}

/// Drops local credential and agent variables that Claude has no use for, keeping its own auth and
/// provider configuration intact.
QProcessEnvironment claudeEnvironment() {
    QProcessEnvironment env = Shell::environment();
    for (const char *name : {"GH_TOKEN", "GITHUB_TOKEN", "GITHUB_ENTERPRISE_TOKEN", "GIT_ASKPASS", "SSH_ASKPASS",
                             "SSH_AUTH_SOCK", "SSH_AGENT_PID", "GPG_AGENT_INFO"}) {
        env.remove(QLatin1String(name));
    }
    return env;
}

/// Runs the CLI and returns the JSON object it prints, or throws saying what went wrong.
Task<QJsonObject> run(QStringList args, QString prompt, QString worktree, CancelToken cancel) {
    const ShellResult result = co_await Shell::run("claude", args, worktree, prompt.toUtf8(), cancel, claudeEnvironment());
    cancel.check();
    const QJsonObject json = QJsonDocument::fromJson(result.out).object();
    if (!json.contains("type")) {
        const QString detail = result.err.isEmpty() ? result.text() : result.err;
        throw Error(QStringLiteral("Claude Code failed: %1").arg(detail.trimmed().left(500)));
    }
    co_return json;
}

QString failureText(const QJsonObject &json) {
    const QString text = json.value("result").toString();
    return (text.isEmpty() ? QStringLiteral("unknown error") : text).left(500);
}

struct Queue {
    QList<QList<PRFile>> pending;
    int next = 0;
    std::exception_ptr failure;
    /// Stops the other batches once one has failed, or when the caller cancels.
    CancelToken stop;
};

Task<void> worker(std::shared_ptr<Queue> queue, QList<PRFile> allFiles, PRDetails pr, QString worktree, QString model,
                  std::function<void(QHash<QString, FileAnalysis>)> onBatch) {
    while (queue->next < queue->pending.size() && !queue->failure && !queue->stop.cancelled()) {
        const QList<PRFile> batch = queue->pending[queue->next++];
        try {
            const auto result = co_await Claude::analyse(batch, allFiles, pr, worktree, model, queue->stop);
            if (!queue->stop.cancelled()) onBatch(result);
        } catch (...) {
            if (!queue->failure) queue->failure = std::current_exception();
            queue->stop.cancel();
        }
    }
}

} // namespace

Task<QHash<QString, FileAnalysis>> Claude::analyse(QList<PRFile> batch, QList<PRFile> allFiles, PRDetails pr, QString worktree,
                                                   QString model, CancelToken cancel) {
    const QJsonObject json = co_await run(arguments(Prompts::analysisSystem, Prompts::analysisSchema, model),
                                          Analysis::prompt(batch, allFiles, pr), worktree, cancel);
    if (json.value("is_error").toBool() || !json.contains("structured_output")) {
        throw Error(QStringLiteral("Claude Code returned no analysis: %1").arg(failureText(json)));
    }
    co_return Analysis::parse(json.value("structured_output"), batch);
}

Task<void> Claude::analyseAll(QList<PRFile> files, QList<PRFile> allFiles, PRDetails pr, QString worktree, QString model,
                              CancelToken cancel, std::function<void(QHash<QString, FileAnalysis>)> onBatch) {
    auto queue = std::make_shared<Queue>();
    queue->pending = Analysis::batches(files);
    cancel.onCancel([stop = queue->stop] { stop.cancel(); });

    Task<void> first = worker(queue, allFiles, pr, worktree, model, onBatch);
    Task<void> second = worker(queue, allFiles, pr, worktree, model, onBatch);
    Task<void> third = worker(queue, allFiles, pr, worktree, model, onBatch);
    co_await first;
    co_await second;
    co_await third;
    cancel.check();
    if (queue->failure) std::rethrow_exception(queue->failure);
}

Task<QList<FileGroup>> Claude::group(QList<PRFile> files, QHash<QString, FileAnalysis> analyses, PRDetails pr, QString worktree,
                                     QString model, CancelToken cancel) {
    const QJsonObject json = co_await run(arguments(Prompts::groupingSystem, Prompts::groupingSchema, model),
                                          Grouping::prompt(files, analyses, pr), worktree, cancel);
    if (json.value("is_error").toBool() || !json.contains("structured_output")) {
        throw Error(QStringLiteral("Claude Code returned no groups: %1").arg(failureText(json)));
    }
    QStringList paths;
    for (const PRFile &file : files) paths.append(file.path);
    co_return Grouping::parse(json.value("structured_output"), paths);
}

Task<QString> Claude::answer(QString prompt, QString model, QString worktree, CancelToken cancel) {
    const QJsonObject json = co_await run(arguments(Prompts::askSystem, {}, model), prompt, worktree, cancel);
    const QString text = json.value("result").toString().trimmed();
    if (json.value("is_error").toBool() || text.isEmpty()) {
        throw Error(QStringLiteral("Claude Code gave no answer: %1").arg(failureText(json)));
    }
    co_return text;
}
