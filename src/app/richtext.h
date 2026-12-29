#pragma once

#include <QImage>
#include <QPointer>
#include <QQuickItem>
#include <QSet>
#include <QTimer>

#include <memory>

/// GitHub-rendered HTML (descriptions, comments) as text that can be selected and copied, with links
/// that can be clicked and `<details>` sections that fold.
///
/// The HTML is laid out by litehtml (third_party/litehtml) under GitHub's own Markdown stylesheet
/// (resources/github-markdown-*.css), so it looks as it does on GitHub without each style being
/// imitated here. It is painted in strips, and only the strips in or near view are painted and kept:
/// a long description costs no more than the part of it on screen.
class RichText : public QQuickItem {
    Q_OBJECT
    /// The HTML as GitHub gave it.
    Q_PROPERTY(QString html READ html WRITE setHtml NOTIFY htmlChanged)
    Q_PROPERTY(int pixelSize READ pixelSize WRITE setPixelSize NOTIFY pixelSizeChanged)

public:
    explicit RichText(QQuickItem *parent = nullptr);
    ~RichText() override;

    QString html() const { return source; }
    void setHtml(const QString &html);
    int pixelSize() const { return size; }
    /// A picture some text has already fetched, by address; empty if there is none. Safe from any thread.
    static QImage fetchedPicture(const QUrl &url);
    /// Remembers a picture that was fetched elsewhere (the lightbox), so other views can reuse it.
    static void rememberPicture(const QUrl &url, const QImage &image);
    void setPixelSize(int pixels);

signals:
    void htmlChanged();
    void pixelSizeChanged();
    /// A link was clicked. `image` is the address of the picture it shows or leads to, if it is one.
    void linkActivated(QString link, QString image);
    /// A link or picture was right-clicked, at this point in the item.
    void linkMenuRequested(QString link, QString image, qreal x, qreal y);

protected:
    QSGNode *updatePaintNode(QSGNode *old, UpdatePaintNodeData *) override;
    void geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry) override;
    void itemChange(ItemChange change, const ItemChangeData &data) override;
    void componentComplete() override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void hoverMoveEvent(QHoverEvent *event) override;
    void hoverLeaveEvent(QHoverEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;

private slots:
    /// Works out which strips are in or near view, and has them painted if that has changed.
    void checkVisible();

private:
    class Page;
    friend class Page;

    void rebuild();
    void layOut();
    /// Marks the strips touching this area, or all of them, as needing to be painted again.
    void repaint(const QRectF &area);
    void repaintAll();
    /// Follows the scrolling area this is in, and everything between, so checkVisible runs when any of them moves.
    void watch();
    /// A link was clicked: a folding section's summary line opens or closes it, anything else is passed on.
    void follow(const QString &address, const QString &image);
    QImage strip(int index, qreal ratio) const;
    /// Starts or stops painting animated pictures, depending on whether the page has any.
    void startAnimations();

    QString source;
    int size = 13;
    /// The laid-out HTML and what litehtml needs to draw it.
    std::unique_ptr<Page> page;
    /// The folding sections the reader has opened or closed, by their number from the top.
    QSet<int> toggled;
    /// The scrolling area this is in, if any, and the connections that follow it.
    QPointer<QQuickItem> viewport;
    /// How far to shift what is drawn so that it lands on whole pixels of the screen. Where this sits in
    /// the window can be a fraction of a pixel (a centred column, a half-scrolled list), and text drawn
    /// there comes out smeared.
    QPointF nudge;
    QList<QMetaObject::Connection> watching;
    /// The strips in or near view, first and last; and those of them to paint again.
    int firstStrip = 0;
    int lastStrip = -1;
    QSet<int> stale;
    bool allStale = true;
    QTimer animationTimer;
};
