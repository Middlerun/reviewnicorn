#include "analysis.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>

QString Paths::root() {
    const QString overridden = qEnvironmentVariable("REVIEWNICORN_DATA_DIR");
    const QString root = !overridden.isEmpty()
        ? QDir(overridden).absolutePath()
        : QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/Reviewnicorn");
    if (root.isEmpty()) return root;
    QDir().mkpath(root);
    // Everything kept here (clones, caches, inbox) can contain private repository data.
    QFile::setPermissions(root, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
    return root;
}

namespace {

QString cachePath(const QString &kind, const PRRef &ref) {
    return QStringLiteral("%1/%2/%3_%4_%5.json").arg(Paths::root(), kind, ref.owner, ref.repo).arg(ref.number);
}

std::optional<QJsonObject> readJson(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return std::nullopt;
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll());
    if (!document.isObject()) return std::nullopt;
    return document.object();
}

void writeJson(const QString &path, const QJsonObject &object) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    // Written to a temporary file and moved into place, so a crash can't leave half a cache behind.
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) return;
    file.write(QJsonDocument(object).toJson(QJsonDocument::Compact));
    if (file.commit()) QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
}

QString prHeading(const PRDetails &pr) {
    return QStringLiteral("# Pull request\n\nTitle: %1\nBase: %2  Head: %3\n\nDescription:\n<description>\n%4\n</description>\n\n")
        .arg(pr.title, pr.baseRefName, pr.headRefName, pr.body.left(6'000));
}

QString fileHeading(const PRFile &file) {
    QString out = QStringLiteral("## %1\n\nStatus: %2").arg(file.path, file.status);
    if (!file.previousPath.isEmpty()) out += QStringLiteral(" (was %1)").arg(file.previousPath);
    out += QStringLiteral(", +%1 -%2\n").arg(file.additions).arg(file.deletions);
    return out;
}

QString fileListLine(const PRFile &file) {
    // One pass over all four, so a "%3" in a file's path is left alone.
    return QStringLiteral("- %1 (%2, +%3 -%4)\n").arg(file.path, file.status, QString::number(file.additions), QString::number(file.deletions));
}

} // namespace

// MARK: Analysis

QString Analysis::prompt(const QList<PRFile> &batch, const QList<PRFile> &allFiles, const PRDetails &pr) {
    QString out = prHeading(pr);
    out += QStringLiteral("# All files changed in this PR (for context)\n\n");
    for (const PRFile &file : allFiles.first(qMin(allFiles.size(), 500))) out += fileListLine(file);
    out += QStringLiteral("\n# Files to analyse\n\nReturn an entry for each of these %1 files.\n\n").arg(batch.size());
    for (const PRFile &file : batch) {
        out += fileHeading(file) + u'\n';
        if (file.hasPatch) {
            const QString patch = file.patchText();
            out += QStringLiteral("<diff>\n%1\n</diff>\n").arg(patch.left(maxPatchChars));
            if (patch.size() > maxPatchChars) out += QStringLiteral("(Diff truncated; read the file in the working directory if needed.)\n");
        } else {
            out += QStringLiteral("(No diff available: binary file, or too large. Inspect the file in the working directory if useful.)\n");
        }
        out += u'\n';
    }
    return out;
}

QList<QList<PRFile>> Analysis::batches(const QList<PRFile> &files, int maxChars, int maxFiles) {
    QList<QList<PRFile>> result;
    QList<PRFile> current;
    int size = 0;
    for (const PRFile &file : files) {
        int characters = 0;
        for (const DiffHunk &hunk : file.hunks) {
            for (const DiffLine &line : hunk.lines) characters += line.text.size() + 1;
        }
        const int cost = qMin(characters, maxPatchChars) + 200;
        if (!current.isEmpty() && (size + cost > maxChars || current.size() >= maxFiles)) {
            result.append(current);
            current.clear();
            size = 0;
        }
        current.append(file);
        size += cost;
    }
    if (!current.isEmpty()) result.append(current);
    return result;
}

QHash<QString, FileAnalysis> Analysis::parse(const QJsonValue &structuredOutput, const QList<PRFile> &batch) {
    QSet<QString> wanted;
    for (const PRFile &file : batch) wanted.insert(file.path);

    QHash<QString, FileAnalysis> analyses;
    for (const QJsonValue entry : structuredOutput["files"].toArray()) {
        const QString path = entry["path"].toString();
        const auto category = Category::fromName(entry["category"].toString());
        if (!wanted.contains(path) || !category) continue;
        FileAnalysis analysis{*category, entry["summary"].toString(), {}};
        for (const QJsonValue note : entry["notes"].toArray()) {
            const int start = note["startLine"].toInt();
            const QString text = note["text"].toString().trimmed();
            if (start <= 0 || text.isEmpty() || analysis.notes.size() >= maxNotesPerFile) continue;
            analysis.notes.append(FileNote{start, qMax(start, note["endLine"].toInt(start)), text});
        }
        analyses.insert(path, analysis);
    }
    return analyses;
}

// MARK: AnalysisCache

std::optional<AnalysisCache::Stored> AnalysisCache::load(const PRRef &ref) {
    const auto object = readJson(cachePath(QStringLiteral("analysis"), ref));
    if (!object || object->value("promptVersion").toInt() != Analysis::promptVersion) return std::nullopt;
    Stored stored;
    stored.promptVersion = Analysis::promptVersion;
    stored.headSHA = object->value("headSHA").toString();
    const QJsonObject entries = object->value("entries").toObject();
    for (auto it = entries.begin(); it != entries.end(); ++it) {
        const QJsonValue saved = it.value();
        const QJsonValue analysis = saved["analysis"];
        const auto category = Category::fromName(analysis["category"].toString());
        if (!category) continue;
        Entry entry{saved["sha"].toString(), FileAnalysis{*category, analysis["summary"].toString(), {}}};
        for (const QJsonValue note : analysis["notes"].toArray()) {
            entry.analysis.notes.append(FileNote{note["startLine"].toInt(), note["endLine"].toInt(), note["text"].toString()});
        }
        stored.entries.insert(it.key(), entry);
    }
    return stored;
}

void AnalysisCache::save(const PRRef &ref, const Stored &stored) {
    QJsonObject entries;
    for (auto it = stored.entries.begin(); it != stored.entries.end(); ++it) {
        QJsonArray notes;
        for (const FileNote &note : it->analysis.notes) {
            notes.append(QJsonObject{{"startLine", note.startLine}, {"endLine", note.endLine}, {"text", note.text}});
        }
        entries.insert(it.key(), QJsonObject{
            {"sha", it->sha},
            {"analysis", QJsonObject{{"category", Category::name(it->analysis.category)}, {"summary", it->analysis.summary}, {"notes", notes}}},
        });
    }
    writeJson(cachePath(QStringLiteral("analysis"), ref),
              QJsonObject{{"promptVersion", stored.promptVersion}, {"headSHA", stored.headSHA}, {"entries", entries}});
}

void AnalysisCache::clear(const PRRef &ref) {
    QFile::remove(cachePath(QStringLiteral("analysis"), ref));
}

// MARK: Grouping

QString Grouping::prompt(const QList<PRFile> &files, const QHash<QString, FileAnalysis> &analyses, const PRDetails &pr) {
    QString out = prHeading(pr);
    out += QStringLiteral("# Files to sort into groups\n\nPut each of these %1 files in exactly one group.\n\n").arg(files.size());
    const int perFile = qMax(400, qMin(4'000, diffBudget / qMax(int(files.size()), 1)));
    for (const PRFile &file : files) {
        out += fileHeading(file);
        const QString summary = analyses.value(file.path).summary;
        if (!summary.isEmpty()) out += QStringLiteral("Summary: %1\n").arg(summary);
        if (file.hasPatch) {
            QStringList parts;
            for (const DiffHunk &hunk : file.hunks) {
                parts.append(hunk.header);
                for (const DiffLine &line : hunk.lines) {
                    const QChar marker = line.kind == DiffLine::Addition ? u'+' : line.kind == DiffLine::Deletion ? u'-' : u' ';
                    parts.append(marker + line.text);
                }
            }
            const QString patch = parts.join(u'\n');
            out += QStringLiteral("\n<diff>\n%1\n</diff>\n").arg(patch.left(perFile));
            if (patch.size() > perFile) out += QStringLiteral("(Diff cut short; read the file in the working directory if needed.)\n");
        }
        out += u'\n';
    }
    return out;
}

QList<FileGroup> Grouping::parse(const QJsonValue &structuredOutput, const QStringList &paths) {
    QList<FileGroup> raw;
    for (const QJsonValue group : structuredOutput["groups"].toArray()) {
        QStringList files;
        for (const QJsonValue file : group["files"].toArray()) {
            if (file.isString()) files.append(file.toString());
        }
        raw.append(FileGroup{group["title"].toString(), group["description"].toString(), files});
    }
    return tidy(raw, paths);
}

QList<FileGroup> Grouping::tidy(const QList<FileGroup> &groups, const QStringList &paths) {
    const QSet<QString> known(paths.cbegin(), paths.cend());
    QSet<QString> taken;
    QList<FileGroup> result;
    for (const FileGroup &group : groups) {
        QStringList files;
        for (const QString &file : group.files) {
            if (!known.contains(file) || taken.contains(file)) continue;
            taken.insert(file);
            files.append(file);
        }
        if (files.isEmpty()) continue;
        const QString title = group.title.trimmed();
        result.append(FileGroup{title.isEmpty() ? QStringLiteral("Untitled") : title, group.description.trimmed(), files});
    }
    return result;
}

QString Grouping::signature(const QList<PRFile> &files) {
    QStringList lines;
    lines.reserve(files.size());
    for (const PRFile &file : files) lines.append(file.path + u':' + file.sha);
    lines.sort();
    return QString::fromLatin1(QCryptographicHash::hash(lines.join(u'\n').toUtf8(), QCryptographicHash::Sha256).toHex());
}

// MARK: GroupCache

std::optional<GroupCache::Stored> GroupCache::load(const PRRef &ref) {
    const auto object = readJson(cachePath(QStringLiteral("groups"), ref));
    if (!object || object->value("promptVersion").toInt() != Grouping::promptVersion) return std::nullopt;
    Stored stored;
    stored.signature = object->value("signature").toString();
    for (const QJsonValue group : object->value("groups").toArray()) {
        QStringList files;
        for (const QJsonValue file : group["files"].toArray()) files.append(file.toString());
        stored.groups.append(FileGroup{group["title"].toString(), group["description"].toString(), files});
    }
    return stored;
}

void GroupCache::save(const PRRef &ref, const QString &signature, const QList<FileGroup> &groups) {
    QJsonArray list;
    for (const FileGroup &group : groups) {
        list.append(QJsonObject{{"title", group.title}, {"description", group.description}, {"files", QJsonArray::fromStringList(group.files)}});
    }
    writeJson(cachePath(QStringLiteral("groups"), ref),
              QJsonObject{{"promptVersion", Grouping::promptVersion}, {"signature", signature}, {"groups", list}});
}

void GroupCache::clear(const PRRef &ref) {
    QFile::remove(cachePath(QStringLiteral("groups"), ref));
}

// MARK: Ask

QString Ask::prompt(const QString &question, const QList<Message> &history, const QString &focus, const PRDetails &pr,
                    const QList<PRFile> &files) {
    QString out = prHeading(pr);
    out += QStringLiteral("# All files changed in this PR\n\n");
    for (const PRFile &file : files.first(qMin(files.size(), 500))) out += fileListLine(file);
    out += QStringLiteral("\n# What the reviewer is looking at\n\n%1\n\n").arg(focus);
    out += QStringLiteral("Each diff line is prefixed with its line number in the new version of the file (removed lines have no number).\n\n");
    if (!history.isEmpty()) {
        out += QStringLiteral("# Conversation so far\n\n");
        for (const Message &message : history) {
            out += QStringLiteral("%1: %2\n\n").arg(message.isUser ? QStringLiteral("Reviewer") : QStringLiteral("You"), message.text);
        }
    }
    out += QStringLiteral("# Question\n\n%1\n").arg(question);
    return out;
}
