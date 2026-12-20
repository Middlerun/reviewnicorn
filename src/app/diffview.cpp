#include "diffview.h"

#include "highlighter.h"
#include "theme.h"

#include <QClipboard>
#include <QFontMetricsF>
#include <QGuiApplication>
#include <QQuickWindow>
#include <QSGNode>
#include <QSGSimpleRectNode>
#include <QSGRendererInterface>
#include <QSGTextNode>

#include <cmath>

namespace {

constexpr int largeDiffLines = 2'000;
/// Width of one line-number column, including the gap after it.
constexpr qreal numberWidth = 48;
/// Room for the "+" that starts a comment.
constexpr qreal plusWidth = 24;
constexpr qreal markerWidth = 12;
constexpr qreal rowPadding = 1.5;
constexpr qreal headerHeight = 24;
/// Rows this far above and below what can be seen are built too, so a scroll has something to show at once.
constexpr qreal buildMargin = 500;
constexpr int tabWidth = 4;
constexpr int maxLineLength = 3'000;
/// How tall the comments under a line are taken to be until QML has measured them.
constexpr qreal attachmentEstimate = 96;

bool isLineRow(int kind) { return kind >= 2; }

} // namespace

DiffView::DiffView(QQuickItem *parent) : QQuickItem(parent) {
    setFlag(ItemHasContents);
    setAcceptHoverEvents(true);
    setAcceptedMouseButtons(Qt::LeftButton);
    font = Theme::shared().monoFont();
    const QFontMetricsF metrics(font);
    characterWidth = metrics.horizontalAdvance(QLatin1Char('0'));
    lineHeight = std::ceil(metrics.height());
    connect(&Theme::shared(), &Theme::changed, this, &DiffView::redraw);
}

// MARK: Properties

void DiffView::setStore(PRStore *store) {
    if (storePointer == store) return;
    if (storePointer) storePointer->disconnect(this);
    storePointer = store;
    if (store) {
        connect(store, &PRStore::displayChanged, this, [this](const QString &path) {
            if (path == filePath) reload();
        });
        connect(store, &PRStore::notesChanged, this, &DiffView::reload);
        connect(store, &PRStore::threadsChanged, this, &DiffView::markLayoutDirty);
        connect(store, &PRStore::draftsChanged, this, &DiffView::markLayoutDirty);
        connect(store, &PRStore::composingChanged, this, &DiffView::markLayoutDirty);
        connect(store, &PRStore::findChanged, this, &DiffView::redraw);
    }
    emit storeChanged();
    reload();
}

void DiffView::setPath(const QString &path) {
    if (filePath == path) return;
    filePath = path;
    emit pathChanged();
    reload();
}

void DiffView::setSplit(bool split) {
    if (splitMode == split) return;
    splitMode = split;
    emit splitChanged();
    reload();
}

void DiffView::setWhole(bool whole) {
    if (wholeMode == whole) return;
    wholeMode = whole;
    emit wholeChanged();
    reload();
}

void DiffView::setViewTop(qreal top) {
    if (visibleTop == top) return;
    visibleTop = top;
    emit viewChanged();
    polish();
}

void DiffView::setViewHeight(qreal height) {
    if (visibleHeight == height) return;
    visibleHeight = height;
    emit viewChanged();
    polish();
}

void DiffView::geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry) {
    QQuickItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.width() != oldGeometry.width()) markLayoutDirty();
}

// MARK: Content

DiffView::Cell DiffView::cell(const DiffLine &line, bool commentable) const {
    Cell result;
    result.present = true;
    result.line = line;
    const QString text = line.text.left(maxLineLength);
    result.columns.reserve(text.size() + 1);
    result.display.reserve(text.size());
    for (const QChar character : text) {
        result.columns.append(int(result.display.size()));
        if (character == u'\t') {
            result.display.append(QString(tabWidth - int(result.display.size()) % tabWidth, u' '));
        } else {
            result.display.append(character);
        }
    }
    result.columns.append(int(result.display.size()));
    if (commentable) {
        if (const auto anchor = line.anchor()) {
            result.lineKey = LineKey{filePath, anchor->first, anchor->second};
            result.key = result.lineKey->encoded();
        }
    }
    return result;
}

void DiffView::reload() {
    rows.clear();
    hunks.clear();
    pins.clear();
    tail.reset();
    notice.clear();
    large = false;
    lineCount = 0;
    selecting = {};
    const PRFile *file = storePointer ? storePointer->file(filePath) : nullptr;
    if (file) {
        const PRFile shown = wholeMode ? storePointer->wholeDisplayFile(*file) : storePointer->displayFile(*file);
        lineCount = shown.lineCount();
        if (!file->hasPatch) {
            notice = file->status == QLatin1String("renamed") && file->additions + file->deletions == 0
                ? QStringLiteral("File renamed without changes.")
                : QStringLiteral("No diff to show: binary file, or too large for GitHub to include.");
        } else if (shown.hunks.isEmpty()) {
            notice = QStringLiteral("Only whitespace changes.");
        } else if (!wholeMode && lineCount > largeDiffLines && !storePointer->largeDiffShown(filePath)) {
            large = true;
        } else {
            language = Highlighter::language(filePath);
            // Notes belong to the diff list; the whole-file sheet has nowhere to draw them.
            if (!wholeMode) pins = storePointer->notePins(*file);
            hunks = shown.hunks;
            tail = shown.tail;
            for (int index = 0; index < hunks.size(); index++) {
                Row heading;
                heading.kind = Row::Hunk;
                heading.hunk = index;
                rows.append(heading);
                if (splitMode) {
                    for (const SplitPair &pair : splitPairs(hunks[index])) {
                        Row row;
                        row.kind = Row::Pair;
                        // Comments on the left anchor to removed lines only; unchanged lines anchor on the
                        // right, as on GitHub. Revealed context takes no comments.
                        if (pair.left) row.left = cell(*pair.left, pair.left->kind == DiffLine::Deletion);
                        if (pair.right) row.right = cell(*pair.right, pair.right->kind != DiffLine::Deletion);
                        rows.append(row);
                    }
                } else {
                    for (const DiffLine &line : hunks[index].lines) {
                        Row row;
                        row.kind = Row::Line;
                        row.left = cell(line, true);
                        rows.append(row);
                    }
                }
            }
            if (tail) {
                Row row;
                row.kind = Row::Tail;
                rows.append(row);
            }
        }
    }
    emit contentChanged();
    emit selectionChanged();
    relayout();
}

// MARK: Layout

qreal DiffView::halfWidth() const { return std::floor((width() - 1) / 2); }

qreal DiffView::codeLeft(bool right) const {
    return (right ? halfWidth() + 1 : 0) + numberWidth * (splitMode ? 1 : 2) + plusWidth + markerWidth;
}

int DiffView::columnsPerLine() const {
    const qreal available = (splitMode ? halfWidth() : width()) - codeLeft(false) - 8;
    return qMax(10, int(std::floor(available / characterWidth)));
}

int DiffView::visualLines(const Cell &cell, int columns) const {
    if (!cell.present || cell.display.isEmpty()) return 1;
    return int((cell.display.size() + columns - 1) / columns);
}

void DiffView::markLayoutDirty() {
    layoutDirty = true;
    polish();
}

void DiffView::relayout() {
    layoutDirty = false;
    const int columns = columnsPerLine();
    QList<QVariantMap> headerItems, attachmentItems, noteItems;
    qreal y = 0;
    auto textHeight = [&](int lines) { return lines * lineHeight + rowPadding * 2; };
    auto attach = [&](Row &row, const Cell &cell, qreal x, qreal span, qreal inset) {
        if (!cell.lineKey || !storePointer || !storePointer->hasAttachments(*cell.lineKey)) return;
        row.attachmentHeight = qMax(row.attachmentHeight, attachmentHeights.value(cell.key, attachmentEstimate));
        attachmentItems.append({{"id", cell.key}, {"key", cell.key}, {"x", x}, {"y", row.y + row.height}, {"width", span}, {"inset", inset}});
    };
    auto pin = [&](const Row &row, const Cell &cell) {
        if (!cell.present || cell.line.kind == DiffLine::Deletion || cell.line.newLine <= 0) return;
        const QList<FileNote> found = pins.value(cell.line.newLine);
        for (int index = 0; index < found.size(); index++) {
            noteItems.append({{"id", QStringLiteral("%1#%2#%3").arg(filePath).arg(cell.line.newLine).arg(index)},
                              {"y", row.y}, {"stack", index}, {"text", found[index].text}, {"label", found[index].lineLabel()}});
        }
    };
    for (Row &row : rows) {
        row.y = y;
        row.attachmentHeight = 0;
        switch (row.kind) {
        case Row::Hunk: {
            row.height = headerHeight;
            const DiffHunk &hunk = hunks[row.hunk];
            QVariantMap item{{"id", QStringLiteral("hunk:") + (hunk.lines.isEmpty() ? QString::number(row.hunk) : hunk.lines.first().id())},
                             {"kind", "hunk"}, {"y", y}, {"header", hunk.header},
                             {"lineID", hunk.lines.isEmpty() ? QString() : hunk.lines.first().id()},
                             {"gapCount", 0}};
            if (hunk.gapAbove) {
                item["gapFrom"] = hunk.gapAbove->first;
                item["gapTo"] = hunk.gapAbove->second;
                item["gapCount"] = hunk.gapAbove->second - hunk.gapAbove->first + 1;
            }
            headerItems.append(item);
            break;
        }
        case Row::Tail:
            row.height = headerHeight;
            headerItems.append({{"id", "tail"}, {"kind", "tail"}, {"y", y}, {"from", tail->from},
                                {"count", tail->through ? *tail->through - tail->from + 1 : -1}});
            break;
        case Row::Line:
            row.height = textHeight(visualLines(row.left, columns));
            attach(row, row.left, 0, width(), 60);
            pin(row, row.left);
            break;
        case Row::Pair:
            row.height = textHeight(qMax(visualLines(row.left, columns), visualLines(row.right, columns)));
            attach(row, row.left, 0, halfWidth(), 48);
            attach(row, row.right, halfWidth() + 1, halfWidth(), 48);
            pin(row, row.right);
            break;
        }
        y += row.height + row.attachmentHeight;
    }
    // Both halves of a side-by-side row are given the height of the taller one, so the grey behind them meets.
    for (QVariantMap &item : attachmentItems) {
        const int index = rowAt(item["y"].toDouble() - 1);
        item["rowHeight"] = index >= 0 ? rows[index].attachmentHeight : 0.0;
    }
    setImplicitHeight(y);
    headers.setItems(headerItems);
    attachments.setItems(attachmentItems);
    notes.setItems(noteItems);
    redraw();
}

void DiffView::setAttachmentHeight(QString key, qreal height) {
    if (qAbs(attachmentHeights.value(key, -1) - height) < 0.5) return;
    attachmentHeights.insert(key, height);
    markLayoutDirty();
}

int DiffView::rowAt(qreal y) const {
    if (rows.isEmpty()) return -1;
    int low = 0, high = int(rows.size()) - 1;
    while (low < high) {
        const int middle = (low + high + 1) / 2;
        if (rows[middle].y <= y) low = middle; else high = middle - 1;
    }
    return low;
}

qreal DiffView::lineY(QString lineID) const {
    for (const Row &row : rows) {
        if (!isLineRow(row.kind)) continue;
        if ((row.left.present && row.left.line.id() == lineID) || (row.right.present && row.right.line.id() == lineID)) return row.y;
    }
    return -1;
}

// MARK: Drawing

void DiffView::redraw() {
    prepared.clear();
    generation++;
    polish();
    update();
}

void DiffView::updatePolish() {
    if (layoutDirty) relayout();
    if (rows.isEmpty() || visibleHeight <= 0 || width() <= 0) {
        if (!prepared.empty()) {
            prepared.clear();
            update();
        }
        return;
    }
    const qreal top = visibleTop - buildMargin, bottom = visibleTop + visibleHeight + buildMargin;
    const int first = qMax(0, rowAt(top));
    int last = first;
    bool changed = false;
    for (int index = first; index < rows.size() && rows[index].y < bottom; index++) {
        last = index;
        if (!isLineRow(rows[index].kind) || prepared.contains(index)) continue;
        prepared.emplace(index, prepare(index));
        changed = true;
    }
    for (auto it = prepared.begin(); it != prepared.end();) {
        if (it->first < first || it->first > last) {
            it = prepared.erase(it);
            changed = true;
        } else {
            ++it;
        }
    }
    if (changed) update();
}

std::shared_ptr<QTextLayout> DiffView::layout(const QString &text, const QList<QTextLayout::FormatRange> &formats) const {
    auto result = std::make_shared<QTextLayout>(text, font);
    QTextOption option;
    option.setWrapMode(QTextOption::NoWrap);
    result->setTextOption(option);
    result->setFormats(formats);
    result->beginLayout();
    QTextLine line = result->createLine();
    line.setLineWidth(1'000'000);
    line.setPosition(QPointF(0, 0));
    result->endLayout();
    return result;
}

DiffView::Prepared DiffView::prepare(int index) const {
    const Row &row = rows[index];
    Prepared result;
    result.y = row.y;
    if (row.kind == Row::Line) {
        addCell(result, index, row.left, false, row.height);
    } else {
        addCell(result, index, row.left, false, row.height);
        addCell(result, index, row.right, true, row.height);
        result.rects.push_back({QRectF(halfWidth(), 0, 1, row.height + row.attachmentHeight), Theme::shared().border});
    }
    return result;
}

void DiffView::addCell(Prepared &result, int index, const Cell &cell, bool right, qreal rowHeight) const {
    const Theme &theme = Theme::shared();
    const qreal left = right ? halfWidth() + 1 : 0;
    const qreal span = splitMode ? halfWidth() : width();
    if (!cell.present) {
        result.rects.push_back({QRectF(left, 0, span, rowHeight), theme.emptyHalf});
        return;
    }
    const DiffLine &line = cell.line;
    // In the side-by-side view a line is only coloured on the side it changed on.
    const bool removed = line.kind == DiffLine::Deletion && (!splitMode || !right);
    const bool added = line.kind == DiffLine::Addition && (!splitMode || right);
    if (removed || added) result.rects.push_back({QRectF(left, 0, span, rowHeight), removed ? theme.removed : theme.added});
    if (cell.lineKey && storePointer && storePointer->inComposingRange(*cell.lineKey)) {
        result.rects.push_back({QRectF(left, 0, span, rowHeight), theme.composingRange});
    }

    auto plain = [&](const QString &text, const QColor &color) {
        QTextLayout::FormatRange range;
        range.start = 0;
        range.length = int(text.size());
        range.format.setForeground(color);
        return layout(text, {range});
    };
    auto number = [&](int value, qreal column) {
        if (value <= 0) return;
        const QString text = QString::number(value);
        result.texts.push_back({QPointF(left + column + numberWidth - 4 - text.size() * characterWidth, rowPadding), plain(text, theme.tertiary)});
    };
    if (splitMode) {
        number(right ? line.newLine : line.oldLine, 0);
    } else {
        number(line.oldLine, 0);
        number(line.newLine, numberWidth);
    }
    const qreal codeX = codeLeft(right);
    if (removed || added) {
        result.texts.push_back({QPointF(codeX - markerWidth + (markerWidth - characterWidth) / 2, rowPadding),
                                plain(removed ? QStringLiteral("−") : QStringLiteral("+"), theme.secondary)});
    }

    const int columns = columnsPerLine();
    const int length = int(cell.display.size());
    // A stretch of the line, in display columns, as one rectangle per visual line it touches.
    auto mark = [&](int from, int to, const QColor &color) {
        from = qBound(0, from, length);
        to = qBound(0, to, length + 1);
        for (int start = from; start < to;) {
            const int visual = start / columns;
            const int end = qMin(to, (visual + 1) * columns);
            result.rects.push_back({QRectF(codeX + (start - visual * columns) * characterWidth, rowPadding + visual * lineHeight,
                                           (end - start) * characterWidth, lineHeight), color});
            start = end;
        }
    };
    const int textLength = int(cell.columns.size()) - 1;
    for (const auto &[start, count] : line.changed) {
        if (start + count <= textLength) mark(cell.columns[start], cell.columns[start + count], removed ? theme.removedPart : theme.addedPart);
    }
    const QString query = storePointer ? storePointer->findQuery() : QString();
    if (!query.isEmpty()) {
        const auto current = storePointer->currentFind();
        const QColor color = current && current->path == filePath && current->lineID == line.id() ? theme.foundCurrent : theme.found;
        const QString text = line.text.left(maxLineLength);
        for (qsizetype at = text.indexOf(query, 0, Qt::CaseInsensitive); at >= 0; at = text.indexOf(query, at + query.size(), Qt::CaseInsensitive)) {
            mark(cell.columns[at], cell.columns[at + query.size()], color);
        }
    }
    if (selecting.active && (!splitMode || selecting.anchor.right == right)) {
        const bool forward = selecting.anchor.row < selecting.head.row
            || (selecting.anchor.row == selecting.head.row && selecting.anchor.column <= selecting.head.column);
        const Position &low = forward ? selecting.anchor : selecting.head, &high = forward ? selecting.head : selecting.anchor;
        if (index >= low.row && index <= high.row) {
            // A line that the selection runs past the end of shows one more cell, for its line break.
            mark(index == low.row ? low.column : 0, index == high.row ? high.column : length + 1, theme.textSelection);
        }
    }

    // Colours: one format per token, moved to where the token's characters ended up.
    QList<QTextLayout::FormatRange> formats;
    for (const Highlighter::Span &span : Highlighter::highlight(line.text.left(maxLineLength), language, line.startsInBlockComment)) {
        if (span.token == Highlighter::Token::Plain || span.start + span.length > textLength) continue;
        QTextLayout::FormatRange range;
        range.start = cell.columns[span.start];
        range.length = cell.columns[span.start + span.length] - range.start;
        range.format.setForeground(span.token == Highlighter::Token::Keyword ? theme.synKeyword
                                   : span.token == Highlighter::Token::String ? theme.synString
                                   : span.token == Highlighter::Token::Number ? theme.synNumber : theme.synComment);
        formats.append(range);
    }
    for (int start = 0, visual = 0; start < length; start += columns, visual++) {
        const int end = qMin(length, start + columns);
        QList<QTextLayout::FormatRange> within;
        for (const QTextLayout::FormatRange &range : std::as_const(formats)) {
            const int from = qMax(range.start, start), to = qMin(range.start + range.length, end);
            if (from >= to) continue;
            QTextLayout::FormatRange part = range;
            part.start = from - start;
            part.length = to - from;
            within.append(part);
        }
        result.texts.push_back({QPointF(codeX, rowPadding + visual * lineHeight), layout(cell.display.mid(start, end - start), within)});
    }
}

QSGNode *DiffView::updatePaintNode(QSGNode *old, UpdatePaintNodeData *) {
    QSGNode *root = old;
    // The software renderer places rows added to a tree it has already drawn as if the item were at the
    // window's corner, so for it the rows are all made again whenever one is new. The GPU renderers add
    // rows where they belong, and keep the ones they have.
    if (root && window()->rendererInterface()->graphicsApi() == QSGRendererInterface::Software) {
        const bool adding = nodeGeneration != generation
            || std::any_of(prepared.begin(), prepared.end(), [&](const auto &entry) { return !nodes.contains(entry.first); });
        if (adding) {
            delete root;
            root = nullptr;
        }
    }
    if (!root) {
        root = new QSGNode;
        nodes.clear();
    }
    for (auto it = nodes.begin(); it != nodes.end();) {
        if (nodeGeneration != generation || !prepared.contains(it.key())) {
            root->removeChildNode(it.value());
            delete it.value();
            it = nodes.erase(it);
        } else {
            ++it;
        }
    }
    nodeGeneration = generation;
    const QColor textColor = Theme::shared().text;
    for (const auto &[index, row] : prepared) {
        if (nodes.contains(index)) continue;
        auto *node = new QSGTransformNode;
        QMatrix4x4 matrix;
        matrix.translate(0, float(row.y));
        node->setMatrix(matrix);
        for (const auto &[rect, color] : row.rects) {
            auto *fill = new QSGSimpleRectNode(rect, color);
            fill->setFlag(QSGNode::OwnedByParent);
            node->appendChildNode(fill);
        }
        if (!row.texts.empty()) {
            QSGTextNode *text = window()->createTextNode();
            text->setFlag(QSGNode::OwnedByParent);
            text->setColor(textColor);
            text->setRenderType(QSGTextNode::NativeRendering);
            for (const auto &[position, layout] : row.texts) text->addTextLayout(position, layout.get());
            node->appendChildNode(text);
        }
        root->appendChildNode(node);
        nodes.insert(index, node);
    }
    return root;
}

// MARK: Pointer

void DiffView::updateHover(QPointF point) {
    QString key;
    QPointF position = hoverPosition;
    const int index = rowAt(point.y());
    if (index >= 0 && isLineRow(rows[index].kind) && point.y() < rows[index].y + rows[index].height && point.y() >= 0) {
        const bool right = splitMode && point.x() > width() / 2;
        key = cellAt(rows[index], right).key;
        // The right half starts after the left half and the line between them.
        position = QPointF((right ? halfWidth() + 1 : 0) + numberWidth * (splitMode ? 1 : 2), rows[index].y);
    }
    // The pointer moves far more often than it changes line.
    if (key == hoverKey && (key.isEmpty() || position == hoverPosition)) return;
    hoverKey = key;
    hoverPosition = position;
    emit hoverChanged();
}

void DiffView::hoverMoveEvent(QHoverEvent *event) { updateHover(event->position()); }

void DiffView::hoverLeaveEvent(QHoverEvent *) { updateHover(QPointF(-1, -1)); }

DiffView::Position DiffView::positionAt(QPointF point, std::optional<bool> side) const {
    Position result;
    int index = rowAt(point.y());
    if (index < 0) return result;
    // Headings hold no text; the nearest line does.
    int forward = index, backward = index;
    while (forward < rows.size() && !isLineRow(rows[forward].kind)) forward++;
    while (backward >= 0 && !isLineRow(rows[backward].kind)) backward--;
    index = forward < rows.size() ? forward : backward;
    if (index < 0) return result;
    const Row &row = rows[index];
    result.row = index;
    result.right = side ? *side : splitMode && point.x() > width() / 2;
    const Cell &cell = cellAt(row, result.right);
    const int columns = columnsPerLine();
    const int length = int(cell.display.size());
    if (point.y() < row.y) {
        result.column = 0;
    } else if (point.y() >= row.y + row.height) {
        result.column = length;
    } else {
        const int visual = qBound(0, int((point.y() - row.y - rowPadding) / lineHeight), visualLines(cell, columns) - 1);
        const int across = qBound(0, int(std::lround((point.x() - codeLeft(result.right)) / characterWidth)), columns);
        result.column = qMin(length, visual * columns + across);
    }
    return result;
}

void DiffView::mousePressEvent(QMouseEvent *event) {
    const QPointF point = event->position();
    updateHover(point);
    // The "+" is drawn by QML but pressed here, so that it never takes the pointer away from the rows.
    if (!hoverKey.isEmpty() && storePointer && point.x() >= hoverPosition.x() && point.x() < hoverPosition.x() + plusWidth) {
        // Shift-click stretches the comment being written to this line.
        storePointer->beginComposing(hoverKey, event->modifiers().testFlag(Qt::ShiftModifier));
        return;
    }
    forceActiveFocus(Qt::MouseFocusReason);
    const Position position = positionAt(point);
    if (position.row < 0) {
        event->ignore();
        return;
    }
    if (event->modifiers().testFlag(Qt::ShiftModifier) && selecting.active) {
        selecting.head = positionAt(point, selecting.anchor.right);
    } else {
        selecting = {true, position, position};
    }
    dragging = true;
    emit selectionChanged();
    redraw();
}

void DiffView::mouseMoveEvent(QMouseEvent *event) {
    if (!dragging) return;
    const Position head = positionAt(event->position(), selecting.anchor.right);
    if (head == selecting.head) return;
    selecting.head = head;
    emit selectionChanged();
    redraw();
}

void DiffView::mouseReleaseEvent(QMouseEvent *) {
    dragging = false;
    if (selecting.active && selecting.anchor == selecting.head) clearSelection();
}

void DiffView::mouseDoubleClickEvent(QMouseEvent *event) {
    const Position position = positionAt(event->position());
    if (position.row < 0) return;
    const QString text = cellAt(rows[position.row], position.right).display;
    auto isWord = [&](int at) { return at >= 0 && at < text.size() && (text[at].isLetterOrNumber() || text[at] == u'_'); };
    int from = position.column, to = position.column;
    while (isWord(from - 1)) from--;
    while (isWord(to)) to++;
    if (from == to) return;
    selecting = {true, {position.row, position.right, from}, {position.row, position.right, to}};
    dragging = false;
    emit selectionChanged();
    redraw();
}

void DiffView::keyPressEvent(QKeyEvent *event) {
    if (event->matches(QKeySequence::Copy) && hasSelection()) {
        copySelection();
    } else if (event->key() == Qt::Key_Escape && selecting.active) {
        clearSelection();
    } else {
        event->ignore();
    }
}

QString DiffView::selectedText() const {
    if (!hasSelection()) return {};
    const bool forward = selecting.anchor.row < selecting.head.row
        || (selecting.anchor.row == selecting.head.row && selecting.anchor.column <= selecting.head.column);
    const Position &low = forward ? selecting.anchor : selecting.head, &high = forward ? selecting.head : selecting.anchor;
    QStringList lines;
    for (int index = low.row; index <= high.row && index < rows.size(); index++) {
        if (!isLineRow(rows[index].kind)) continue;
        const Cell &cell = cellAt(rows[index], low.right);
        if (!cell.present) continue;
        const int from = index == low.row ? low.column : 0;
        const int to = index == high.row ? high.column : int(cell.display.size());
        lines.append(cell.display.mid(from, to - from));
    }
    return lines.join(u'\n');
}

void DiffView::copySelection() {
    const QString text = selectedText();
    if (!text.isEmpty()) QGuiApplication::clipboard()->setText(text);
}

void DiffView::clearSelection() {
    if (!selecting.active) return;
    selecting = {};
    emit selectionChanged();
    redraw();
}
