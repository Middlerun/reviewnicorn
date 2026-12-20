#pragma once

#include "analysis.h"
#include "task.h"

#include <functional>

/// The work handed to the Claude Code CLI. Each call runs `claude -p` in a checkout of the PR head with
/// read-only tools; nothing is kept by the CLI between calls.
namespace Claude {

/// Summarises and categorises one batch of files, with `allFiles` given for context.
/// `model` is an alias passed to `claude --model`; empty uses the CLI's default.
Task<QHash<QString, FileAnalysis>> analyse(QList<PRFile> batch, QList<PRFile> allFiles, PRDetails pr, QString worktree,
                                           QString model, CancelToken cancel = {});

/// Analyses `files` in batches, three at a time, reporting each batch's results as it lands.
Task<void> analyseAll(QList<PRFile> files, QList<PRFile> allFiles, PRDetails pr, QString worktree, QString model,
                      CancelToken cancel, std::function<void(QHash<QString, FileAnalysis>)> onBatch);

/// Sorts the PR's files into its logical changes, in reading order.
Task<QList<FileGroup>> group(QList<PRFile> files, QHash<QString, FileAnalysis> analyses, PRDetails pr, QString worktree,
                             QString model, CancelToken cancel = {});

/// Answers a question; `prompt` comes from `Ask::prompt`.
Task<QString> answer(QString prompt, QString model, QString worktree, CancelToken cancel = {});

}
