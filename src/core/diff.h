#pragma once

#include "models.h"

#include <vector>

/// A set of line numbers, kept as sorted ranges.
class LineSet {
    /// Closed ranges (first, last), in order, with a gap between each and the next.
    QList<QPair<int, int>> ranges;

public:
    LineSet() = default;
    LineSet(int first, int last) { insert(first, last); }

    void insert(int first, int last);
    /// The parts of the set that fall within first...last, in order.
    QList<QPair<int, int>> within(int first, int last) const;
    bool isEmpty() const { return ranges.isEmpty(); }
    /// A short text that is the same for equal sets, for cache keys.
    QString key() const;
    bool operator==(const LineSet &) const = default;
};

/// The new version of a file, for showing lines the diff leaves out.
struct FileText {
    QStringList lines;
    /// Whether each line begins inside a block comment, for syntax colouring.
    QList<bool> startsInBlockComment;

    FileText() = default;
    FileText(const QString &text, const QString &path);
};

namespace DiffParser {
/// Parses the `patch` text GitHub returns for a file (hunks only, no file headers).
QList<DiffHunk> parse(const QString &patch);
/// The same, and works out which lines sit inside block comments, for syntax colouring.
QList<DiffHunk> parse(const QString &patch, const QString &path);
/// Reads the starting line numbers out of `@@ -12,7 +14,9 @@`.
QPair<int, int> parseHunkStart(const QString &header);
}

/// Works out which parts of a changed line actually differ from the line it replaced.
namespace IntralineDiff {
/// Lines longer than this are left without part highlighting.
inline constexpr int maxLineLength = 1000;

struct Changes {
    QList<QPair<int, int>> oldRanges;
    QList<QPair<int, int>> newRanges;
};

/// Pairs each run of deletions with the additions that follow it, in order, and marks the differing parts.
QList<DiffLine> mark(QList<DiffLine> lines);
/// Ranges (start, length) that differ between two lines, compared token by token.
/// Returns nothing when the lines have too little in common for the highlight to mean anything.
Changes changes(const QString &oldText, const QString &newText);
}

/// Finds which elements of `a` are missing from `b` and which elements of `b` are new, keeping the
/// longest run of elements the two have in common, in order.
void sequenceDiff(const QStringList &a, const QStringList &b, std::vector<bool> &removed, std::vector<bool> &inserted);
