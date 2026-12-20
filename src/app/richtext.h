#pragma once

#include <QHash>
#include <QImage>
#include <QQuickItem>
#include <QSet>
#include <QTextDocument>
#include <QUrl>

/// GitHub-rendered HTML (descriptions, comments) as text that can be selected and copied, with links
/// that can be clicked.
///
/// It draws the whole document afresh whenever anything about it changes, selection included. Qt Quick's
/// own TextEdit redraws only the parts it thinks a selection touched, and gets that wrong around tables:
/// text above the first table vanished and text beside a selection was drawn twice, which looked bold.
class RichText : public QQuickItem {
    Q_OBJECT
    /// The HTML as GitHub gave it. It is adjusted for display here (see Html::tidy).
    Q_PROPERTY(QString html READ html WRITE setHtml NOTIFY htmlChanged)
    Q_PROPERTY(int pixelSize READ pixelSize WRITE setPixelSize NOTIFY pixelSizeChanged)
    /// The address of the link under the pointer, or empty.
    Q_PROPERTY(QString hoveredLink READ hoveredLink NOTIFY hoveredLinkChanged)

public:
    explicit RichText(QQuickItem *parent = nullptr);

    QString html() const { return source; }
    void setHtml(const QString &html);
    int pixelSize() const { return size; }
    void setPixelSize(int pixels);
    QString hoveredLink() const { return link; }

signals:
    void htmlChanged();
    void pixelSizeChanged();
    void hoveredLinkChanged();
    void linkActivated(const QString &link);

protected:
    QSGNode *updatePaintNode(QSGNode *old, UpdatePaintNodeData *) override;
    void geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void hoverMoveEvent(QHoverEvent *event) override;
    void hoverLeaveEvent(QHoverEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;

private:
    /// A document that asks this item for the pictures it shows.
    class Document : public QTextDocument {
    public:
        explicit Document(RichText *owner) : owner(owner) {}

    protected:
        QVariant loadResource(int type, const QUrl &name) override;

    private:
        RichText *owner;
    };

    void rebuild();
    void layOut();
    int positionAt(const QPointF &point) const;
    void setHoveredLink(const QString &link);
    void select(int from, int to);
    QString selectedText() const;
    /// A picture the document wants: from memory if it has arrived, otherwise fetched, and empty for now.
    QVariant picture(const QUrl &url);
    void fetch(const QUrl &url);
    /// Marks inline code and gives it a little room either side; its rounded background is drawn in updatePaintNode.
    void styleCode();
    /// Turns the summary lines of folding sections from links into plain text that knows its section.
    void styleSummaries();
    /// The folding section whose summary line is at this point, or -1.
    int detailsAt(const QPointF &point) const;
    /// Gives tables GitHub's look: single hairlines, roomy cells, every other row shaded.
    void styleTables();
    /// Gives every picture its size: its own, or less when there isn't the room.
    void sizePictures();

    QString source;
    int size = 13;
    Document document{this};
    QString link;
    /// The selection runs from where the mouse went down to where it is now; equal when nothing is selected.
    int anchor = 0;
    int cursor = 0;
    bool selecting = false;
    QString pressedLink;
    int pressedDetails = -1;
    /// The folding sections the reader has opened or closed, by their number from the top.
    QSet<int> toggled;
    /// Pictures as they arrived, by address. An empty one failed, or is still on its way.
    QHash<QUrl, QImage> pictures;
};
