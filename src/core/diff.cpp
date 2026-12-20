#include "diff.h"

#include "highlighter.h"

// MARK: LineSet

void LineSet::insert(int first, int last) {
    if (last < first) return;
    QList<QPair<int, int>> merged;
    bool placed = false;
    for (const auto &range : ranges) {
        if (range.second < first - 1) {
            merged.append(range);
        } else if (range.first > last + 1) {
            if (!placed) {
                merged.append({first, last});
                placed = true;
            }
            merged.append(range);
        } else {
            // Overlapping or touching: absorb it into the range being inserted.
            first = qMin(first, range.first);
            last = qMax(last, range.second);
        }
    }
    if (!placed) merged.append({first, last});
    ranges = merged;
}

QList<QPair<int, int>> LineSet::within(int first, int last) const {
    QList<QPair<int, int>> result;
    for (const auto &range : ranges) {
        const int low = qMax(range.first, first), high = qMin(range.second, last);
        if (low <= high) result.append({low, high});
    }
    return result;
}

QString LineSet::key() const {
    QString text;
    for (const auto &range : ranges) text += QString::number(range.first) + u'-' + QString::number(range.second) + u',';
    return text;
}

// MARK: FileText

FileText::FileText(const QString &text, const QString &path) {
    lines = text.split(u'\n');
    for (QString &line : lines) {
        if (line.endsWith(u'\r')) line.chop(1);
    }
    // A final newline ends the last line; it doesn't start another.
    if (!lines.isEmpty() && lines.last().isEmpty()) lines.removeLast();
    const QString language = Highlighter::language(path);
    bool inside = false;
    startsInBlockComment.reserve(lines.size());
    for (const QString &line : std::as_const(lines)) {
        startsInBlockComment.append(inside);
        inside = Highlighter::endsInBlockComment(line, language, inside);
    }
}

// MARK: Sequence comparison

void sequenceDiff(const QStringList &a, const QStringList &b, std::vector<bool> &removed, std::vector<bool> &inserted) {
    const int n = a.size(), m = b.size();
    removed.assign(n, false);
    inserted.assign(m, false);

    // What the two share at each end needs no comparing.
    int head = 0;
    while (head < n && head < m && a[head] == b[head]) head++;
    int tail = 0;
    while (tail < n - head && tail < m - head && a[n - 1 - tail] == b[m - 1 - tail]) tail++;
    const int rows = n - head - tail, columns = m - head - tail;
    if (rows == 0 || columns == 0) {
        for (int i = 0; i < rows; i++) removed[head + i] = true;
        for (int j = 0; j < columns; j++) inserted[head + j] = true;
        return;
    }
    // Too much to compare exactly: call the whole middle changed.
    if (qint64(rows) * columns > 6'000'000) {
        for (int i = 0; i < rows; i++) removed[head + i] = true;
        for (int j = 0; j < columns; j++) inserted[head + j] = true;
        return;
    }

    // length[i][j] is the longest common subsequence of a[head+i...] and b[head+j...].
    const int width = columns + 1;
    std::vector<int> length(size_t(rows + 1) * width, 0);
    for (int i = rows - 1; i >= 0; i--) {
        for (int j = columns - 1; j >= 0; j--) {
            length[i * width + j] = a[head + i] == b[head + j]
                ? length[(i + 1) * width + j + 1] + 1
                : qMax(length[(i + 1) * width + j], length[i * width + j + 1]);
        }
    }
    int i = 0, j = 0;
    while (i < rows && j < columns) {
        if (a[head + i] == b[head + j]) {
            i++;
            j++;
        } else if (length[(i + 1) * width + j] >= length[i * width + j + 1]) {
            removed[head + i++] = true;
        } else {
            inserted[head + j++] = true;
        }
    }
    while (i < rows) removed[head + i++] = true;
    while (j < columns) inserted[head + j++] = true;
}

// MARK: DiffParser

QPair<int, int> DiffParser::parseHunkStart(const QString &header) {
    const auto parts = QStringView(header).split(u' ', Qt::SkipEmptyParts);
    if (parts.size() < 3) return {0, 0};
    auto start = [](QStringView part) {
        const auto numbers = part.mid(1).split(u',');
        return numbers.isEmpty() ? 0 : numbers.first().toInt();
    };
    return {start(parts[1]), start(parts[2])};
}

QList<DiffHunk> DiffParser::parse(const QString &patch) {
    QList<DiffHunk> hunks;
    bool hasHeader = false;
    QString header;
    QList<DiffLine> lines;
    int oldNo = 0, newNo = 0;

    auto flush = [&] {
        if (hasHeader) hunks.append(DiffHunk{header, IntralineDiff::mark(lines), std::nullopt});
        lines.clear();
    };

    const auto rawLines = QStringView(patch).split(u'\n');
    for (QStringView raw : rawLines) {
        const QStringView line = raw.endsWith(u'\r') ? raw.chopped(1) : raw;
        if (line.startsWith(u"@@")) {
            flush();
            header = line.toString();
            hasHeader = true;
            std::tie(oldNo, newNo) = parseHunkStart(header);
            continue;
        }
        if (!hasHeader || line.isEmpty()) continue;
        DiffLine parsed;
        parsed.text = line.mid(1).toString();
        switch (line.front().unicode()) {
        case u'+':
            parsed.kind = DiffLine::Addition;
            parsed.newLine = newNo++;
            break;
        case u'-':
            parsed.kind = DiffLine::Deletion;
            parsed.oldLine = oldNo++;
            break;
        case u' ':
            parsed.kind = DiffLine::Context;
            parsed.oldLine = oldNo++;
            parsed.newLine = newNo++;
            break;
        default:
            continue; // "\ No newline at end of file"
        }
        lines.append(parsed);
    }
    flush();
    return hunks;
}

QList<DiffHunk> DiffParser::parse(const QString &patch, const QString &path) {
    const QString language = Highlighter::language(path);
    QList<DiffHunk> hunks = parse(patch);
    for (DiffHunk &hunk : hunks) {
        // The old and new sides of a diff are separate texts, so each tracks its own comment state.
        bool oldInside = false, newInside = false;
        for (DiffLine &line : hunk.lines) {
            switch (line.kind) {
            case DiffLine::Deletion:
                line.startsInBlockComment = oldInside;
                oldInside = Highlighter::endsInBlockComment(line.text, language, oldInside);
                break;
            case DiffLine::Addition:
                line.startsInBlockComment = newInside;
                newInside = Highlighter::endsInBlockComment(line.text, language, newInside);
                break;
            case DiffLine::Context:
                line.startsInBlockComment = newInside;
                newInside = Highlighter::endsInBlockComment(line.text, language, newInside);
                oldInside = Highlighter::endsInBlockComment(line.text, language, oldInside);
                break;
            }
        }
    }
    return hunks;
}

// MARK: IntralineDiff

namespace {

struct LineToken {
    int start = 0;
    int length = 0;
    bool blank = false;
};

/// Splits a line into words, runs of whitespace, and single punctuation characters.
QList<LineToken> tokens(const QString &line) {
    auto kind = [](QChar c) { return c.isLetterOrNumber() || c == u'_' ? 0 : c.isSpace() ? 1 : 2; };
    QList<LineToken> result;
    int start = 0;
    for (int index = 0; index < line.size(); index++) {
        const int k = kind(line[index]);
        if (index + 1 == line.size() || k == 2 || kind(line[index + 1]) != k) {
            result.append({start, index + 1 - start, k == 1});
            start = index + 1;
        }
    }
    return result;
}

/// The share of a line's non-blank characters that sit in changed tokens.
double changedShare(const QList<LineToken> &tokens, const std::vector<bool> &changed) {
    int total = 0, different = 0;
    for (int i = 0; i < tokens.size(); i++) {
        if (tokens[i].blank) continue;
        total += tokens[i].length;
        if (changed[i]) different += tokens[i].length;
    }
    return total == 0 ? 0 : double(different) / total;
}

QList<QPair<int, int>> changedRanges(const QList<LineToken> &tokens, const std::vector<bool> &changed) {
    QList<QPair<int, int>> result;
    for (int i = 0; i < tokens.size(); i++) {
        if (!changed[i]) continue;
        if (!result.isEmpty() && result.last().first + result.last().second == tokens[i].start) {
            result.last().second += tokens[i].length;
        } else {
            result.append({tokens[i].start, tokens[i].length});
        }
    }
    return result;
}

QStringList texts(const QString &line, const QList<LineToken> &tokens) {
    QStringList result;
    result.reserve(tokens.size());
    for (const LineToken &token : tokens) result.append(line.mid(token.start, token.length));
    return result;
}

} // namespace

IntralineDiff::Changes IntralineDiff::changes(const QString &oldText, const QString &newText) {
    if (oldText == newText || oldText.size() > maxLineLength || newText.size() > maxLineLength) return {};
    const auto a = tokens(oldText), b = tokens(newText);
    std::vector<bool> removed, inserted;
    sequenceDiff(texts(oldText, a), texts(newText, b), removed, inserted);
    // When most of both lines differ, the line was rewritten and the whole-line colour says enough.
    if (changedShare(a, removed) > 0.7 && changedShare(b, inserted) > 0.7) return {};
    return {changedRanges(a, removed), changedRanges(b, inserted)};
}

QList<DiffLine> IntralineDiff::mark(QList<DiffLine> lines) {
    int i = 0;
    while (i < lines.size()) {
        if (lines[i].kind != DiffLine::Deletion) {
            i++;
            continue;
        }
        const int deletionStart = i;
        while (i < lines.size() && lines[i].kind == DiffLine::Deletion) i++;
        const int additionStart = i;
        while (i < lines.size() && lines[i].kind == DiffLine::Addition) i++;
        const int pairs = qMin(additionStart - deletionStart, i - additionStart);
        for (int n = 0; n < pairs; n++) {
            const Changes change = changes(lines[deletionStart + n].text, lines[additionStart + n].text);
            lines[deletionStart + n].changed = change.oldRanges;
            lines[additionStart + n].changed = change.newRanges;
        }
    }
    return lines;
}

// MARK: Preparing a file for display

PRFile PRFile::ignoringWhitespace() const {
    auto squashed = [](const QList<DiffLine> &lines) {
        QStringList result;
        result.reserve(lines.size());
        for (const DiffLine &line : lines) {
            QString text;
            text.reserve(line.text.size());
            for (QChar c : line.text) {
                if (!c.isSpace()) text.append(c);
            }
            result.append(text);
        }
        return result;
    };

    PRFile copy = *this;
    copy.hunks.clear();
    for (const DiffHunk &hunk : hunks) {
        QList<DiffLine> out;
        bool stillChanged = false;
        const QList<DiffLine> &lines = hunk.lines;
        int i = 0;
        while (i < lines.size()) {
            if (lines[i].kind == DiffLine::Context) {
                out.append(lines[i++]);
                continue;
            }
            QList<DiffLine> removals, additions;
            while (i < lines.size() && lines[i].kind == DiffLine::Deletion) removals.append(lines[i++]);
            while (i < lines.size() && lines[i].kind == DiffLine::Addition) additions.append(lines[i++]);

            std::vector<bool> removed, inserted;
            sequenceDiff(squashed(removals), squashed(additions), removed, inserted);
            // Lines in neither set are the same on both sides once whitespace is ignored, in order.
            int r = 0, a = 0;
            while (r < removals.size() || a < additions.size()) {
                while (r < removals.size() && removed[r]) {
                    out.append(removals[r++]);
                    stillChanged = true;
                }
                while (a < additions.size() && inserted[a]) {
                    out.append(additions[a++]);
                    stillChanged = true;
                }
                if (r < removals.size() && a < additions.size()) {
                    DiffLine same;
                    same.kind = DiffLine::Context;
                    same.oldLine = removals[r].oldLine;
                    same.newLine = additions[a].newLine;
                    same.text = additions[a].text;
                    same.startsInBlockComment = additions[a].startsInBlockComment;
                    out.append(same);
                    r++;
                    a++;
                }
            }
        }
        if (!stillChanged) continue;
        for (DiffLine &line : out) line.changed.clear();
        copy.hunks.append(DiffHunk{hunk.header, IntralineDiff::mark(out), std::nullopt});
    }
    return copy;
}

PRFile PRFile::revealing(const LineSet &revealed, const FileText *text) const {
    QList<DiffHunk> out;
    QList<DiffLine> current;
    std::optional<QPair<int, int>> currentGap;
    std::optional<QString> currentHeader;
    // Hidden lines seen since the last line that was kept.
    std::optional<QPair<int, int>> hidden;
    // The next line each side expects, which says how old and new numbers line up between hunks.
    int oldNext = 1, newNext = 1;

    auto flush = [&] {
        if (current.isEmpty()) return;
        QString header;
        if (currentHeader) {
            header = *currentHeader;
        } else {
            int oldFirst = 0, oldCount = 0, newFirst = 0, newCount = 0;
            for (const DiffLine &line : std::as_const(current)) {
                if (line.oldLine > 0 && oldCount++ == 0) oldFirst = line.oldLine;
                if (line.newLine > 0 && newCount++ == 0) newFirst = line.newLine;
            }
            header = QStringLiteral("@@ -%1,%2 +%3,%4 @@").arg(oldFirst).arg(oldCount).arg(newFirst).arg(newCount);
        }
        out.append(DiffHunk{header, current, currentGap});
        current.clear();
        currentGap.reset();
        currentHeader.reset();
    };

    // Starts a hunk if none is open, or notes that the open one is no longer a hunk GitHub sent.
    auto open = [&](const std::optional<QString> &header) {
        if (current.isEmpty()) {
            currentGap = hidden;
            currentHeader = header;
        } else {
            currentHeader.reset();
        }
        hidden.reset();
    };

    // Handles the lines first..<end between two hunks (or before the first, or after the last).
    auto between = [&](int first, int end) {
        if (end <= first) return;
        const int delta = newNext - oldNext;
        int cursor = first;
        auto hide = [&](int upTo) {
            if (upTo <= cursor) return;
            flush();
            hidden = qMakePair(cursor, upTo - 1);
        };
        if (text) {
            for (const auto &shown : revealed.within(first, end - 1)) {
                hide(shown.first);
                open(std::nullopt);
                for (int number = shown.first; number <= shown.second && number <= text->lines.size(); number++) {
                    DiffLine line;
                    line.kind = DiffLine::Context;
                    line.oldLine = number - delta;
                    line.newLine = number;
                    line.text = text->lines[number - 1];
                    line.startsInBlockComment = text->startsInBlockComment[number - 1];
                    line.isExtra = true;
                    current.append(line);
                }
                cursor = shown.second + 1;
            }
        }
        hide(end);
    };

    for (const DiffHunk &hunk : hunks) {
        const auto [oldStart, newStart] = DiffParser::parseHunkStart(hunk.header);
        int oldCount = 0, newCount = 0;
        for (const DiffLine &line : hunk.lines) {
            if (line.kind != DiffLine::Addition) oldCount++;
            if (line.kind != DiffLine::Deletion) newCount++;
        }
        // A side with no lines in the hunk is numbered by the line before it.
        const int oldFirst = oldCount == 0 ? oldStart + 1 : oldStart;
        const int newFirst = newCount == 0 ? newStart + 1 : newStart;
        between(newNext, newFirst);
        open(hunk.header);
        current += hunk.lines;
        oldNext = oldFirst + oldCount;
        newNext = newFirst + newCount;
    }

    PRFile copy = *this;
    if (text) {
        between(newNext, text->lines.size() + 1);
        flush();
        copy.tail = hidden ? std::optional(DiffTail{hidden->first, hidden->second}) : std::nullopt;
    } else {
        flush();
        // An added file's diff is the whole file, and a removed file has nothing left to show.
        const bool mayHaveMore = hasPatch && status != QLatin1String("added") && status != QLatin1String("removed");
        copy.tail = mayHaveMore ? std::optional(DiffTail{newNext, std::nullopt}) : std::nullopt;
    }
    copy.hunks = out;
    return copy;
}
