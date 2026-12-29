#include "models.h"

#include <QRegularExpression>

namespace {

bool validOwner(const QString &owner) {
    static const QRegularExpression re(QStringLiteral("^[A-Za-z0-9](?:[A-Za-z0-9-]*[A-Za-z0-9])?$"));
    return !owner.isEmpty() && owner.size() <= 100 && re.match(owner).hasMatch();
}

bool validRepo(const QString &repo) {
    if (repo.isEmpty() || repo.size() > 100 || repo == QLatin1String(".") || repo == QLatin1String("..")) return false;
    static const QRegularExpression re(QStringLiteral("^[A-Za-z0-9_.-]+$"));
    return re.match(repo).hasMatch();
}

bool validParts(const QString &owner, const QString &repo, int number) {
    return number > 0 && validOwner(owner) && validRepo(repo);
}

} // namespace

bool PRRef::valid() const { return validParts(owner, repo, number); }

std::optional<PRRef> PRRef::parse(const QString &input) {
    static const QRegularExpression patterns[] = {
        QRegularExpression(QStringLiteral(R"(github\.com/([^/\s]+)/([^/\s]+)/pull/(\d+))")),
        QRegularExpression(QStringLiteral(R"(^([^/\s]+)/([^/\s#]+)[#/](\d+)$)")),
    };
    const QString text = input.trimmed();
    for (const auto &pattern : patterns) {
        const auto match = pattern.match(text);
        if (!match.hasMatch()) continue;
        bool ok = false;
        const int number = match.captured(3).toInt(&ok);
        const QString owner = match.captured(1), repo = match.captured(2);
        if (!ok || !validParts(owner, repo, number)) continue;
        return PRRef{owner, repo, number};
    }
    return std::nullopt;
}

QString Category::name(FileCategory category) {
    switch (category) {
    case FileCategory::Risky: return QStringLiteral("risky");
    case FileCategory::Important: return QStringLiteral("important");
    case FileCategory::Routine: return QStringLiteral("routine");
    case FileCategory::Trivial: return QStringLiteral("trivial");
    }
    return {};
}

std::optional<FileCategory> Category::fromName(const QString &name) {
    for (FileCategory category : all) {
        if (Category::name(category) == name) return category;
    }
    return std::nullopt;
}

QString Category::label(FileCategory category) {
    QString text = name(category);
    text[0] = text[0].toUpper();
    return text;
}

QString Category::help(FileCategory category) {
    switch (category) {
    case FileCategory::Risky: return QStringLiteral("Needs careful review");
    case FileCategory::Important: return QStringLiteral("Worth understanding, for this PR or for how the codebase is changing");
    case FileCategory::Routine: return QStringLiteral("Ordinary change, not especially risky or important");
    case FileCategory::Trivial: return QStringLiteral("Imports, lint fixes and similar; little attention needed");
    }
    return {};
}

QString FileNote::lineLabel() const {
    return startLine == endLine ? QStringLiteral("L%1").arg(startLine) : QStringLiteral("L%1–%2").arg(startLine).arg(endLine);
}

QString LineKey::encoded() const {
    return path + u'|' + (side == DiffSide::Left ? u'L' : u'R') + u'|' + QString::number(line);
}

std::optional<LineKey> LineKey::decode(const QString &text) {
    // The path may itself contain "|", so the two fields after it are read from the end.
    const int last = text.lastIndexOf(u'|');
    const int middle = last > 0 ? text.lastIndexOf(u'|', last - 1) : -1;
    if (middle < 0) return std::nullopt;
    bool ok = false;
    const int line = text.mid(last + 1).toInt(&ok);
    if (!ok) return std::nullopt;
    return LineKey{text.left(middle), text.mid(middle + 1, last - middle - 1) == u"L" ? DiffSide::Left : DiffSide::Right, line};
}

QString LineKey::label(const std::optional<LineKey> &start, const LineKey &end) {
    if (!start || *start == end) return QStringLiteral("Line %1").arg(end.line);
    return QStringLiteral("Lines %1–%2").arg(start->line).arg(end.line);
}

std::optional<QPair<DiffSide, int>> DiffLine::anchor() const {
    if (isExtra) return std::nullopt;
    if (kind == Deletion) {
        if (oldLine > 0) return qMakePair(DiffSide::Left, oldLine);
        return std::nullopt;
    }
    if (newLine > 0) return qMakePair(DiffSide::Right, newLine);
    return std::nullopt;
}

QString DiffHunk::numberedText() const {
    auto numbered = [](int number) {
        const QString text = number > 0 ? QString::number(number) : QString();
        return text.rightJustified(6, u' ') + u' ';
    };
    QStringList out{header};
    out.reserve(lines.size() + 1);
    for (const DiffLine &line : lines) {
        switch (line.kind) {
        case DiffLine::Addition: out.append(numbered(line.newLine) + u'+' + line.text); break;
        case DiffLine::Deletion: out.append(numbered(0) + u'-' + line.text); break;
        case DiffLine::Context: out.append(numbered(line.newLine) + u' ' + line.text); break;
        }
    }
    return out.join(u'\n');
}

int PRFile::lineCount() const {
    int count = 0;
    for (const DiffHunk &hunk : hunks) count += hunk.lines.size();
    return count;
}

bool PRFile::isTest() const {
    const QString lower = u'/' + path.toLower();
    const QString name = lower.section(u'/', -1);
    static const QStringList dirMarkers = {"/__tests__/", "/__snapshots__/", "/__mocks__/", "/__fixtures__/", "/test/",
                                           "/tests/", "/spec/", "/e2e/", "/fixtures/"};
    for (const QString &marker : dirMarkers) {
        if (lower.contains(marker)) return true;
    }
    static const QStringList nameMarkers = {".test.", ".spec.", "_test.", "_spec.", ".snap", "tests.swift", "test.java", "test.kt"};
    for (const QString &marker : nameMarkers) {
        if (name.contains(marker)) return true;
    }
    return name.startsWith(QLatin1String("test_"));
}

QString PRFile::patchText() const {
    QStringList parts;
    parts.reserve(hunks.size());
    for (const DiffHunk &hunk : hunks) parts.append(hunk.numberedText());
    return parts.join(u'\n');
}

QHash<int, QList<FileNote>> PRFile::notePins(const QList<FileNote> &notes) const {
    QList<int> lines;
    for (const DiffHunk &hunk : hunks) {
        for (const DiffLine &line : hunk.lines) {
            if (line.kind != DiffLine::Deletion && line.newLine > 0) lines.append(line.newLine);
        }
    }
    QHash<int, QList<FileNote>> pins;
    if (lines.isEmpty()) return pins;
    for (const FileNote &note : notes) {
        int pinned = 0;
        for (int line : lines) {
            if (line >= note.startLine && line <= note.endLine) {
                pinned = line;
                break;
            }
        }
        if (pinned == 0) {
            pinned = lines.first();
            for (int line : lines) {
                if (qAbs(line - note.startLine) < qAbs(pinned - note.startLine)) pinned = line;
            }
        }
        pins[pinned].append(note);
    }
    return pins;
}

QList<SplitPair> splitPairs(const DiffHunk &hunk) {
    QList<SplitPair> rows;
    QList<DiffLine> deletions, additions;
    auto flush = [&] {
        const int count = qMax(deletions.size(), additions.size());
        for (int i = 0; i < count; i++) {
            SplitPair pair;
            if (i < deletions.size()) pair.left = deletions[i];
            if (i < additions.size()) pair.right = additions[i];
            rows.append(pair);
        }
        deletions.clear();
        additions.clear();
    };
    for (const DiffLine &line : hunk.lines) {
        switch (line.kind) {
        case DiffLine::Deletion:
            if (!additions.isEmpty()) flush();
            deletions.append(line);
            break;
        case DiffLine::Addition:
            additions.append(line);
            break;
        case DiffLine::Context:
            flush();
            rows.append(SplitPair{line, line});
            break;
        }
    }
    flush();
    return rows;
}

QVariantMap User::toVariant() const {
    if (isNull()) return {};
    return {{"login", login}, {"avatarUrl", avatarUrl}};
}

QVariantMap Reviewer::toVariant() const {
    static const char *names[] = {"approved", "changesRequested", "commented", "dismissed", "pending"};
    return {
        {"login", user.login},
        {"avatarUrl", user.avatarUrl},
        {"state", QString::fromLatin1(names[state])},
        {"asCodeOwner", asCodeOwner},
        {"ownerHandle", ownerHandle},
    };
}

std::optional<LineKey> ReviewThread::key() const {
    if (line <= 0) return std::nullopt;
    return LineKey{path, side, line};
}

QVariantMap ReviewThread::toVariant() const {
    QVariantList commentList;
    for (const ThreadComment &comment : comments) {
        commentList.append(QVariantMap{
            {"id", comment.id},
            {"author", comment.author.toVariant()},
            {"bodyHTML", comment.bodyHTML},
            {"date", comment.date.toMSecsSinceEpoch()},
            {"meta", comment.meta},
        });
    }
    return {
        {"id", id},
        {"isResolved", isResolved},
        {"isOutdated", isOutdated},
        {"path", path},
        {"line", line},
        {"startLine", startLine},
        {"diffHunk", diffHunk},
        {"comments", commentList},
    };
}

QStringList PRDetails::reviewerLogins(Reviewer::State state) const {
    QStringList logins;
    for (const Reviewer &reviewer : reviewers) {
        if (reviewer.state == state) logins.append(reviewer.user.login);
    }
    return logins;
}

QString relativeTime(const QDateTime &date, const QDateTime &now) {
    if (!date.isValid()) return {};
    qint64 seconds = date.secsTo(now);
    const bool future = seconds < 0;
    seconds = qAbs(seconds);
    auto phrase = [future](qint64 count, const char *unit) {
        const QString amount = QStringLiteral("%1 %2%3").arg(count).arg(QLatin1String(unit), count == 1 ? QLatin1String("") : QLatin1String("s"));
        return future ? QStringLiteral("in ") + amount : amount + QStringLiteral(" ago");
    };
    if (seconds < 60) return QStringLiteral("just now");
    if (seconds < 3600) return phrase(seconds / 60, "minute");
    if (seconds < 86400) return phrase(seconds / 3600, "hour");
    const qint64 days = seconds / 86400;
    if (days == 1) return future ? QStringLiteral("tomorrow") : QStringLiteral("yesterday");
    if (days < 7) return phrase(days, "day");
    if (days < 14) return future ? QStringLiteral("next week") : QStringLiteral("last week");
    if (days < 30) return phrase(days / 7, "week");
    if (days < 60) return future ? QStringLiteral("next month") : QStringLiteral("last month");
    if (days < 365) return phrase(days / 30, "month");
    if (days < 730) return future ? QStringLiteral("next year") : QStringLiteral("last year");
    return phrase(days / 365, "year");
}
