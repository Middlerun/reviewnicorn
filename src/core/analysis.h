#pragma once

#include "models.h"

#include <QJsonValue>

namespace Paths {
/// Where the app keeps its clones and caches: `Reviewnicorn` in the user's application data directory,
/// or the directory named by REVIEWNICORN_DATA_DIR.
QString root();
}

/// Summarising and categorising changed files. The AI triages; it doesn't review.
namespace Analysis {

/// Bump when the prompt changes in a way that should replace stored analyses.
inline constexpr int promptVersion = 4;
inline constexpr int maxPatchChars = 30'000;
inline constexpr int maxNotesPerFile = 2;

QString prompt(const QList<PRFile> &batch, const QList<PRFile> &allFiles, const PRDetails &pr);

/// Splits files into batches small enough for one prompt each.
QList<QList<PRFile>> batches(const QList<PRFile> &files, int maxChars = 120'000, int maxFiles = 30);

/// Reads the model's structured answer. Entries for files that weren't asked about are dropped.
QHash<QString, FileAnalysis> parse(const QJsonValue &structuredOutput, const QList<PRFile> &batch);

}

/// Persists analyses per PR, with the head commit they were made at and each file's blob SHA,
/// so the app can tell which files have changed since.
namespace AnalysisCache {

struct Entry {
    QString sha;
    FileAnalysis analysis;
};

struct Stored {
    /// Version of the prompt that produced these entries; older ones are discarded on load.
    int promptVersion = 0;
    QString headSHA;
    QHash<QString, Entry> entries;
};

std::optional<Stored> load(const PRRef &ref);
void save(const PRRef &ref, const Stored &stored);
void clear(const PRRef &ref);

}

/// Sorting a PR's files into the logical changes it is made of, in the order they are best read.
/// Like the per-file analysis, this organises the PR for the reviewer; it doesn't review it.
namespace Grouping {

/// Bump when the prompt changes in a way that should replace stored groups.
inline constexpr int promptVersion = 1;
/// Total characters of diff included in the prompt, shared out between the files.
inline constexpr int diffBudget = 160'000;
/// Shown for files that aren't in any group: ones that arrived after the groups were worked out.
inline const QString leftoverTitle = QStringLiteral("Other changes");

QString prompt(const QList<PRFile> &files, const QHash<QString, FileAnalysis> &analyses, const PRDetails &pr);

/// Reads the model's structured answer and tidies it.
QList<FileGroup> parse(const QJsonValue &structuredOutput, const QStringList &paths);

/// Makes groups safe to show: every path appears once, in the first group that named it; paths that
/// aren't in the PR and groups left empty are dropped; headings are trimmed. Files no group named are
/// left out, and shown under `leftoverTitle` by the list.
QList<FileGroup> tidy(const QList<FileGroup> &groups, const QStringList &paths);

/// Identifies the exact set of file versions a grouping was made from.
QString signature(const QList<PRFile> &files);

}

/// Persists a PR's groups, with the file versions they were made from.
namespace GroupCache {

struct Stored {
    QString signature;
    QList<FileGroup> groups;
};

std::optional<Stored> load(const PRRef &ref);
void save(const PRRef &ref, const QString &signature, const QList<FileGroup> &groups);
void clear(const PRRef &ref);

}

/// Answering a reviewer's questions about part of a PR.
namespace Ask {

inline constexpr int maxFocusChars = 60'000;

struct Message {
    bool isUser = false;
    QString text;
};

QString prompt(const QString &question, const QList<Message> &history, const QString &focus, const PRDetails &pr,
               const QList<PRFile> &files);

}
