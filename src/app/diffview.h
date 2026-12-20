#pragma once

#include "models.h"
#include "prstore.h"

#include <QHash>
#include <QPointer>
#include <QQuickItem>
#include <QTextLayout>

#include <map>
#include <memory>
#include <vector>

class QSGNode;

/// The expanded content of a file: hunks, lines, and room for the comments anchored to them.
///
/// It is one item however long the file is. Row heights are worked out by arithmetic (the font is
/// fixed-pitch and lines wrap at a whole number of characters), so the item knows its full height without
/// laying out any text, and only the rows near the visible part exist as scene-graph nodes. Scrolling
/// costs the rows that come into view and nothing else.
///
/// Things that need real controls sit on top as QML items, positioned from the lists this item publishes:
/// hunk headings and the row below the last hunk (`headers`), comment threads and the comment box
/// (`attachments`, whose heights QML reports back), the AI's notes (`notes`) and the "+" under the pointer.
class DiffView : public QQuickItem {
    Q_OBJECT
    Q_PROPERTY(PRStore *store READ store WRITE setStore NOTIFY storeChanged)
    Q_PROPERTY(QString path READ path WRITE setPath NOTIFY pathChanged)
    Q_PROPERTY(bool split READ split WRITE setSplit NOTIFY splitChanged)
    /// Show every line of the file, not only the diff with whatever context has been revealed.
    Q_PROPERTY(bool whole READ whole WRITE setWhole NOTIFY wholeChanged)
    /// The part of this item that can be seen, in its own coordinates.
    Q_PROPERTY(qreal viewTop READ viewTop WRITE setViewTop NOTIFY viewChanged)
    Q_PROPERTY(qreal viewHeight READ viewHeight WRITE setViewHeight NOTIFY viewChanged)
    /// Said in place of a diff when there is none to show; otherwise empty.
    Q_PROPERTY(QString notice MEMBER notice NOTIFY contentChanged)
    /// The diff is long enough that it waits to be asked for; `lineCount` says how long.
    Q_PROPERTY(bool large MEMBER large NOTIFY contentChanged)
    Q_PROPERTY(int lineCount MEMBER lineCount NOTIFY contentChanged)
    /// Rows of `{id, kind: "hunk" or "tail", y, …}`.
    Q_PROPERTY(VariantListModel *headers READ headerModel CONSTANT)
    /// Rows of `{id, key, x, y, width, inset, rowHeight}`: where the comments on a line go.
    Q_PROPERTY(VariantListModel *attachments READ attachmentModel CONSTANT)
    /// Rows of `{id, y, text, label}`.
    Q_PROPERTY(VariantListModel *notes READ noteModel CONSTANT)
    /// The line a comment started from the "+" would go on (an encoded LineKey), or empty to hide the "+".
    Q_PROPERTY(QString hoverKey MEMBER hoverKey NOTIFY hoverChanged)
    Q_PROPERTY(QPointF hoverPosition MEMBER hoverPosition NOTIFY hoverChanged)
    Q_PROPERTY(bool hasSelection READ hasSelection NOTIFY selectionChanged)

public:
    explicit DiffView(QQuickItem *parent = nullptr);

    PRStore *store() const { return storePointer; }
    void setStore(PRStore *store);
    QString path() const { return filePath; }
    void setPath(const QString &path);
    bool split() const { return splitMode; }
    void setSplit(bool split);
    bool whole() const { return wholeMode; }
    void setWhole(bool whole);
    qreal viewTop() const { return visibleTop; }
    void setViewTop(qreal top);
    qreal viewHeight() const { return visibleHeight; }
    void setViewHeight(qreal height);
    VariantListModel *headerModel() { return &headers; }
    VariantListModel *attachmentModel() { return &attachments; }
    VariantListModel *noteModel() { return &notes; }
    bool hasSelection() const { return selecting.active && !(selecting.anchor == selecting.head); }

    /// QML tells the item how tall the comments under a line turned out to be.
    Q_INVOKABLE void setAttachmentHeight(QString key, qreal height);
    /// Where the row holding a line is, from the top of the item; -1 if the line isn't shown.
    Q_INVOKABLE qreal lineY(QString lineID) const;
    Q_INVOKABLE void copySelection();
    Q_INVOKABLE void clearSelection();

signals:
    void storeChanged();
    void pathChanged();
    void splitChanged();
    void wholeChanged();
    void viewChanged();
    void contentChanged();
    void hoverChanged();
    void selectionChanged();

protected:
    void geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry) override;
    void updatePolish() override;
    QSGNode *updatePaintNode(QSGNode *old, UpdatePaintNodeData *) override;
    void hoverMoveEvent(QHoverEvent *event) override;
    void hoverLeaveEvent(QHoverEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    /// One side of a row: a line of the file, ready to draw.
    struct Cell {
        bool present = false;
        DiffLine line;
        /// The line's text with tabs laid out as spaces, and where each of its characters went.
        QString display;
        QList<int> columns;
        /// The line a comment here would be attached to (an encoded LineKey), or empty.
        QString key;
        std::optional<LineKey> lineKey;
    };
    struct Row {
        enum Kind { Hunk, Tail, Line, Pair } kind = Line;
        /// Which hunk a heading row is for.
        int hunk = -1;
        /// For a unified line only `left` is used.
        Cell left, right;
        qreal y = 0;
        /// Height of the text; comments under the row take `attachmentHeight` more.
        qreal height = 0;
        qreal attachmentHeight = 0;
    };
    struct Position {
        int row = -1;
        bool right = false;
        int column = 0;
        bool operator==(const Position &) const = default;
    };
    struct Selection {
        bool active = false;
        Position anchor, head;
    };
    struct Prepared {
        qreal y = 0;
        std::vector<std::pair<QRectF, QColor>> rects;
        std::vector<std::pair<QPointF, std::shared_ptr<QTextLayout>>> texts;
    };

    void reload();
    void relayout();
    void markLayoutDirty();
    std::shared_ptr<QTextLayout> layout(const QString &text, const QList<QTextLayout::FormatRange> &formats) const;
    /// Throws away what has been drawn, so the visible rows are built afresh.
    void redraw();
    Cell cell(const DiffLine &line, bool commentable) const;
    int visualLines(const Cell &cell, int columns) const;
    qreal codeLeft(bool right) const;
    qreal halfWidth() const;
    int columnsPerLine() const;
    int rowAt(qreal y) const;
    Position positionAt(QPointF point, std::optional<bool> side = std::nullopt) const;
    const Cell &cellAt(const Row &row, bool right) const { return right ? row.right : row.left; }
    Prepared prepare(int index) const;
    void addCell(Prepared &prepared, int index, const Cell &cell, bool right, qreal rowHeight) const;
    void updateHover(QPointF point);
    QString selectedText() const;

    QPointer<PRStore> storePointer;
    QString filePath;
    bool splitMode = false;
    bool wholeMode = false;
    qreal visibleTop = 0;
    qreal visibleHeight = 0;

    QString notice;
    bool large = false;
    int lineCount = 0;
    QString language;
    QList<Row> rows;
    QList<DiffHunk> hunks;
    QHash<int, QList<FileNote>> pins;
    std::optional<DiffTail> tail;
    VariantListModel headers;
    VariantListModel attachments;
    VariantListModel notes;
    bool layoutDirty = false;
    QHash<QString, qreal> attachmentHeights;

    QFont font;
    qreal characterWidth = 7;
    qreal lineHeight = 15;

    QString hoverKey;
    QPointF hoverPosition;
    Selection selecting;
    bool dragging = false;

    /// Rows built for drawing, by index. Rebuilt whenever `generation` moves on.
    std::map<int, Prepared> prepared;
    int generation = 0;
    // Touched only while the scene graph is being synchronised.
    QHash<int, QSGNode *> nodes;
    int nodeGeneration = -1;
};
