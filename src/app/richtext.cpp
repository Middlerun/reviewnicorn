#include "richtext.h"

#include "html.h"
#include "theme.h"

#include <QAbstractTextDocumentLayout>
#include <QCache>
#include <QClipboard>
#include <QGuiApplication>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPainter>
#include <QPointer>
#include <QQuickWindow>
#include <QSGImageNode>
#include <QSGRectangleNode>
#include <QSGTextNode>
#include <QTextCursor>
#include <QTextList>
#include <QTextLayout>
#include <QTextTable>

namespace {

QNetworkAccessManager &network() {
    static QNetworkAccessManager manager;
    return manager;
}

/// Pictures already fetched, shared by every piece of text, up to 64 MB. When a pull request is loaded
/// again its text is made again, and a picture that had to be fetched a second time would leave a gap
/// until it arrived, moving everything below it.
QCache<QString, QImage> &fetched() {
    static QCache<QString, QImage> cache(64 * 1024);
    return cache;
}

/// GitHub signs the addresses of pictures in private repositories, differently every time it is asked,
/// so the signature is left out of what a picture is remembered by.
QString pictureKey(const QUrl &url) {
    return url.toString(url.query().contains(QLatin1String("jwt=")) ? QUrl::RemoveQuery : QUrl::None);
}

/// Where a picture's `width` attribute is kept once the picture has been given a fitted size.
constexpr int AskedWidth = QTextFormat::UserProperty + 1;
constexpr qreal CellPaddingX = 12, CellPaddingY = 6;
/// Marks on characters: inline code, the spaces added either side of it, and (plus one) the folding
/// section a summary line opens.
constexpr int InlineCode = QTextFormat::UserProperty + 2;
constexpr int CodeSpace = QTextFormat::UserProperty + 3;
constexpr int Section = QTextFormat::UserProperty + 4;
/// The padding Html::tidy gives a code block.
constexpr qreal CodePadding = 12;

void eachTable(QTextFrame *frame, const std::function<void(QTextTable *)> &visit) {
    for (QTextFrame *child : frame->childFrames()) {
        if (auto *table = qobject_cast<QTextTable *>(child)) visit(table);
        eachTable(child, visit);
    }
}

/// The root of what is drawn, holding the textures its rounded corners share.
struct Drawing : QSGNode {
    std::vector<std::unique_ptr<QSGTexture>> textures;
};

/// Adds rounded rectangles of one colour and corner radius: plain rectangles for the body, and a quarter
/// of one small picture of a disc for each corner, so a tall code block costs no more than a short one.
class Rounded {
public:
    Rounded(QQuickWindow *window, Drawing *root, const QColor &color, qreal radius) : window(window), root(root), color(color), radius(radius) {}

    void add(const QRectF &rect) {
        const QRectF box(std::round(rect.x()), std::round(rect.y()), std::round(rect.width()), std::round(rect.height()));
        if (box.width() < 2 * radius || box.height() < 2 * radius) return plain(box);
        plain(box.adjusted(0, radius, 0, -radius));
        plain(QRectF(box.left() + radius, box.top(), box.width() - 2 * radius, radius));
        plain(QRectF(box.left() + radius, box.bottom() - radius, box.width() - 2 * radius, radius));
        for (int corner = 0; corner < 4; ++corner) {
            const bool right = corner % 2, bottom = corner / 2;
            QSGImageNode *node = window->createImageNode();
            node->setTexture(disc());
            node->setOwnsTexture(false);
            node->setFiltering(QSGTexture::Linear);
            const QSizeF half = QSizeF(disc()->textureSize()) / 2;
            node->setSourceRect(QRectF(right ? half.width() : 0, bottom ? half.height() : 0, half.width(), half.height()));
            node->setRect(QRectF(right ? box.right() - radius : box.left(), bottom ? box.bottom() - radius : box.top(), radius, radius));
            root->appendChildNode(node);
        }
    }

private:
    void plain(const QRectF &rect) {
        QSGRectangleNode *node = window->createRectangleNode();
        node->setRect(rect);
        node->setColor(color);
        root->appendChildNode(node);
    }
    QSGTexture *disc() {
        if (texture) return texture;
        const int across = qMax(2, int(std::ceil(2 * radius * window->effectiveDevicePixelRatio())));
        QImage image(across, across, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        QPainter painter(&image);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        painter.setBrush(color);
        painter.drawEllipse(QRectF(0, 0, across, across));
        painter.end();
        texture = window->createTextureFromImage(image, QQuickWindow::TextureHasAlphaChannel);
        root->textures.emplace_back(texture);
        return texture;
    }

    QQuickWindow *window;
    Drawing *root;
    QColor color;
    qreal radius;
    QSGTexture *texture = nullptr;
};

/// A code block is a table too (Html::tidy), told apart by having no border.
bool isCodeBlock(const QTextTable *table) { return table->format().border() == 0; }

} // namespace

RichText::RichText(QQuickItem *parent) : QQuickItem(parent) {
    setFlag(ItemHasContents);
    setAcceptedMouseButtons(Qt::LeftButton);
    setAcceptHoverEvents(true);
    setCursor(Qt::IBeamCursor);
    document.setDocumentMargin(0);
    // Link and code colours are written into the text, so it is made again when the theme changes.
    connect(&Theme::shared(), &Theme::changed, this, &RichText::rebuild);
}

void RichText::setHtml(const QString &html) {
    if (html == source) return;
    source = html;
    emit htmlChanged();
    rebuild();
}

void RichText::setPixelSize(int pixels) {
    if (pixels == size) return;
    size = pixels;
    emit pixelSizeChanged();
    rebuild();
}

void RichText::rebuild() {
    const Theme &theme = Theme::shared();
    QFont font = QGuiApplication::font();
    font.setPixelSize(size);
    document.setDefaultFont(font);
    document.setIndentWidth(26);
    document.setHtml(Html::tidy(Html::fold(source, toggled), theme.accent.name(), theme.codeBlock.name(), theme.secondary.name()));
    styleSummaries();
    styleCode();
    styleTables();
    anchor = cursor = 0;
    setHoveredLink({});
    layOut();
}

void RichText::styleSummaries() {
    struct Run { int start; int end; QTextCharFormat format; };
    QList<Run> runs;
    for (QTextBlock block = document.begin(); block.isValid(); block = block.next()) {
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const QTextFragment fragment = it.fragment();
            const QString address = fragment.charFormat().anchorHref();
            if (!address.startsWith(QLatin1String("details:"))) continue;
            // No longer a link, so it keeps the colour of the text around it; found again by its mark.
            QTextCharFormat format = fragment.charFormat();
            format.setAnchor(false);
            format.clearProperty(QTextFormat::AnchorHref);
            format.clearForeground();
            format.setProperty(Section, address.mid(8).toInt() + 1);
            runs.append({fragment.position(), fragment.position() + fragment.length(), format});
        }
    }
    QTextCursor at(&document);
    for (const Run &run : runs) {
        at.setPosition(run.start);
        at.setPosition(run.end, QTextCursor::KeepAnchor);
        at.setCharFormat(run.format);
    }
}

void RichText::styleCode() {
    // Html::tidy gives inline code a background colour, which is how it is recognised here. The colour is
    // then taken off: the background is drawn in updatePaintNode, with rounded corners.
    const QColor marker(Theme::shared().codeBlock.name());
    struct Run { int start; int end; };
    QList<Run> runs;
    for (QTextBlock block = document.begin(); block.isValid(); block = block.next()) {
        bool joined = false;
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const QTextFragment fragment = it.fragment();
            const QBrush background = fragment.charFormat().background();
            const bool code = background.style() != Qt::NoBrush && background.color() == marker;
            if (code && joined) runs.last().end = fragment.position() + fragment.length();
            else if (code) runs.append({fragment.position(), fragment.position() + fragment.length()});
            joined = code;
        }
    }
    QFont narrow = document.defaultFont();
    narrow.setPixelSize(12);
    QTextCursor at(&document);
    // From the end, so that what is added doesn't move the runs still to come.
    for (auto run = runs.crbegin(); run != runs.crend(); ++run) {
        at.setPosition(run->start);
        at.setPosition(run->end, QTextCursor::KeepAnchor);
        QTextCharFormat mark;
        mark.setProperty(InlineCode, true);
        mark.setBackground(Qt::NoBrush);
        at.mergeCharFormat(mark);
        // A narrow space either side is the padding. It can't break from the code, and isn't copied.
        at.setPosition(run->start + 1);
        QTextCharFormat space = at.charFormat();
        space.setFont(narrow, QTextCharFormat::FontPropertiesSpecifiedOnly);
        space.setFontFamilies(narrow.families());
        space.setProperty(CodeSpace, true);
        at.setPosition(run->end);
        at.insertText(QString(QChar::Nbsp), space);
        at.setPosition(run->start);
        at.insertText(QString(QChar::Nbsp), space);
    }
}

int RichText::detailsAt(const QPointF &point) const {
    const int position = document.documentLayout()->hitTest(point, Qt::ExactHit);
    if (position < 0) return -1;
    const QTextBlock block = document.findBlock(position);
    for (auto it = block.begin(); !it.atEnd(); ++it) {
        const QTextFragment fragment = it.fragment();
        if (fragment.contains(position)) return fragment.charFormat().intProperty(Section) - 1;
    }
    return -1;
}

void RichText::styleTables() {
    const Theme &theme = Theme::shared();
    eachTable(document.rootFrame(), [&](QTextTable *table) {
        QTextTableFormat format = table->format();
        // Room above and below. A heading's own margin isn't kept in front of a table, so it is given here.
        // Nor is a list's.
        const QTextBlock before = document.findBlock(table->firstPosition() - 1);
        const int level = before.blockFormat().headingLevel();
        format.setTopMargin(level == 0 ? (before.textList() ? 12 : 0) : level <= 2 ? 18 : 12);
        format.setBottomMargin(14);
        if (isCodeBlock(table)) {
            table->setFormat(format);
            // The code ends with an empty paragraph of its own, which would show as a blank last line.
            QTextCursor end = table->cellAt(0, 0).lastCursorPosition();
            if (end.block().text().isEmpty() && end.position() > table->cellAt(0, 0).firstPosition()) end.deletePreviousChar();
            return;
        }
        format.setBorderCollapse(true);
        format.setBorder(1);
        format.setBorderStyle(QTextFrameFormat::BorderStyle_Solid);
        format.setBorderBrush(theme.border);
        format.setCellPadding(0);
        format.setCellSpacing(0);
        table->setFormat(format);
        for (int row = 0; row < table->rows(); ++row) {
            for (int column = 0; column < table->columns(); ++column) {
                QTextTableCell cell = table->cellAt(row, column);
                QTextTableCellFormat look = cell.format().toTableCellFormat();
                look.setLeftPadding(CellPaddingX);
                look.setRightPadding(CellPaddingX);
                look.setTopPadding(CellPaddingY);
                look.setBottomPadding(CellPaddingY);
                look.setBorder(1);
                look.setBorderStyle(QTextFrameFormat::BorderStyle_Solid);
                look.setBorderBrush(theme.border);
                cell.setFormat(look);
            }
        }
    });
}

void RichText::sizePictures() {
    struct Use { int position; int length; QTextImageFormat format; };
    QList<Use> uses;
    for (QTextBlock block = document.begin(); block.isValid(); block = block.next()) {
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const QTextFragment fragment = it.fragment();
            if (fragment.charFormat().isImageFormat()) uses.append({fragment.position(), fragment.length(), fragment.charFormat().toImageFormat()});
        }
    }
    const qreal ratio = window() ? window()->effectiveDevicePixelRatio() : 1;
    QHash<QUrl, int> drawn;
    for (Use &use : uses) {
        const QUrl url(use.format.name());
        const QImage image = pictures.value(url);
        if (!use.format.hasProperty(AskedWidth)) use.format.setProperty(AskedWidth, use.format.width());
        const qreal asked = use.format.doubleProperty(AskedWidth);
        QTextCursor at(&document);
        at.setPosition(use.position);
        // The room a picture has: the width of the text, less what it is indented by. In a table the
        // columns share the width, as they end up doing in a browser when every cell holds a picture.
        qreal room = width();
        if (const QTextTable *table = at.currentTable(); table && !isCodeBlock(table)) {
            room = std::floor((room - 1) / table->columns()) - 2 * CellPaddingX - 1;
        } else {
            if (const QTextList *list = at.currentList()) room -= list->format().indent() * document.indentWidth();
            room -= at.blockFormat().leftMargin() + at.blockFormat().indent() * document.indentWidth();
        }
        room = qMax(room, 16.0);
        at.setPosition(use.position + use.length, QTextCursor::KeepAnchor);
        if (image.isNull()) {
            // Not here yet: the space asked for, if any was, so less moves when it arrives.
            if (asked > 0) use.format.setWidth(qMin(asked, room));
        } else {
            const qreal wide = qMin(asked > 0 ? asked : qreal(image.width()), room);
            use.format.setWidth(wide);
            use.format.setHeight(std::round(wide * image.height() / image.width()));
            drawn[url] = qMax(drawn.value(url), int(std::ceil(wide * ratio)));
        }
        at.setCharFormat(use.format);
    }
    // Scaled down smoothly here; left to the renderer, a large screenshot drawn small comes out jagged.
    for (auto it = drawn.constBegin(); it != drawn.constEnd(); ++it) {
        const QImage image = pictures.value(it.key());
        document.addResource(QTextDocument::ImageResource, it.key(),
                             image.width() > it.value() ? image.scaledToWidth(it.value(), Qt::SmoothTransformation) : image);
    }
}

void RichText::layOut() {
    if (width() <= 0) return;
    sizePictures();
    document.setTextWidth(width());
    setImplicitHeight(std::ceil(document.size().height()));
    update();
}

void RichText::geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry) {
    QQuickItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.width() != oldGeometry.width()) layOut();
}

QSGNode *RichText::updatePaintNode(QSGNode *old, UpdatePaintNodeData *) {
    // Always from scratch: see the note on the class.
    delete old;
    if (document.isEmpty() || width() <= 0) return nullptr;
    const Theme &theme = Theme::shared();
    auto *root = new Drawing;
    // A line under each main heading, as GitHub draws, except one that opens the text.
    for (QTextBlock block = document.begin(); block.isValid(); block = block.next()) {
        const int level = block.blockFormat().headingLevel();
        if (level < 1 || level > 2 || block == document.begin()) continue;
        const QRectF box = document.documentLayout()->blockBoundingRect(block);
        QSGRectangleNode *rule = window()->createRectangleNode();
        rule->setRect(QRectF(box.left(), std::round(box.bottom() + 6), box.width(), 1));
        rule->setColor(theme.border);
        root->appendChildNode(rule);
    }
    // Every other row of a table is shaded: the row under the headings plain, the next shaded, and so on.
    // Drawn here because a cell's own background only reaches as far as its text.
    QColor shade = theme.codeBlock;
    shade.setAlphaF(shade.alphaF() * 0.5);
    Rounded blocks(window(), root, theme.codeBlock, 6), spans(window(), root, theme.codeBlock, 4);
    const auto boxOf = [&](const QTextCursor &at) { return document.documentLayout()->blockBoundingRect(at.block()); };
    eachTable(document.rootFrame(), [&](QTextTable *table) {
        if (isCodeBlock(table)) {
            // The panel behind a block of code.
            const QTextTableCell cell = table->cellAt(0, 0);
            const QRectF first = boxOf(cell.firstCursorPosition()), last = boxOf(cell.lastCursorPosition());
            blocks.add(QRectF(first.left(), first.top(), first.width(), last.bottom() - first.top()).adjusted(-CodePadding, -CodePadding, CodePadding, CodePadding));
            return;
        }
        // The layout doesn't say where a cell is, but the text in it is as wide as the cell less its padding.
        const qreal left = boxOf(table->cellAt(0, 0).firstCursorPosition()).left() - CellPaddingX;
        const qreal right = boxOf(table->cellAt(0, table->columns() - 1).firstCursorPosition()).right() + CellPaddingX;
        for (int row = 2; row < table->rows(); row += 2) {
            qreal top = std::numeric_limits<qreal>::max(), bottom = 0;
            for (int column = 0; column < table->columns(); ++column) {
                const QTextTableCell cell = table->cellAt(row, column);
                if (cell.row() != row || cell.rowSpan() > 1) continue;
                top = qMin(top, boxOf(cell.firstCursorPosition()).top() - CellPaddingY);
                bottom = qMax(bottom, boxOf(cell.lastCursorPosition()).bottom() + CellPaddingY);
            }
            if (bottom <= top) continue;
            QSGRectangleNode *band = window()->createRectangleNode();
            band->setRect(QRectF(left, top, right - left, bottom - top));
            band->setColor(shade);
            root->appendChildNode(band);
        }
    });
    // The background of inline code, a piece for each line it runs over.
    for (QTextBlock block = document.begin(); block.isValid(); block = block.next()) {
        const QTextLayout *layout = block.layout();
        QList<QPair<int, int>> runs;
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const QTextFragment fragment = it.fragment();
            if (!fragment.charFormat().boolProperty(InlineCode)) continue;
            const int start = fragment.position() - block.position(), end = start + fragment.length();
            if (!runs.isEmpty() && runs.last().second == start) runs.last().second = end; else runs.append({start, end});
        }
        if (runs.isEmpty()) continue;
        // Lines are placed from the layout's own position. In a list they start some way in from it, so
        // the corner of the block's bounding box is not the same place.
        const QPointF origin = layout->position();
        const qreal tall = size + 6;
        for (const auto &[start, end] : runs) {
            for (int index = 0; index < layout->lineCount(); ++index) {
                const QTextLine line = layout->lineAt(index);
                const int from = qMax(start, line.textStart()), to = qMin(end, line.textStart() + line.textLength());
                if (from >= to) continue;
                const qreal left = line.cursorToX(from), right = line.cursorToX(to);
                spans.add(QRectF(origin.x() + qMin(left, right), origin.y() + line.y() + (line.height() - tall) / 2, qAbs(right - left), tall));
            }
        }
    }
    QSGTextNode *node = window()->createTextNode();
    node->setColor(theme.text);
    node->setLinkColor(theme.accent);
    node->setSelectionColor(theme.textSelection);
    node->setSelectionTextColor(theme.text);
    node->setRenderType(QSGTextNode::NativeRendering);
    const bool selected = anchor != cursor;
    node->addTextDocument(QPointF(0, 0), &document, selected ? qMin(anchor, cursor) : -1, selected ? qMax(anchor, cursor) : -1);
    root->appendChildNode(node);
    return root;
}

// MARK: Pictures

QVariant RichText::Document::loadResource(int type, const QUrl &name) {
    if (type == QTextDocument::ImageResource) return owner->picture(name);
    return QTextDocument::loadResource(type, name);
}

QVariant RichText::picture(const QUrl &url) {
    const auto known = pictures.constFind(url);
    if (known != pictures.constEnd()) return known->isNull() ? QVariant() : QVariant(*known);
    if (const QImage *kept = fetched().object(pictureKey(url))) {
        pictures.insert(url, *kept);
        return *kept;
    }
    pictures.insert(url, QImage());
    if (url.scheme() == QLatin1String("https") || url.scheme() == QLatin1String("http")) fetch(url);
    return {};
}

void RichText::fetch(const QUrl &url) {
    QNetworkRequest request(url);
    request.setRawHeader("User-Agent", "Reviewnicorn");
    request.setTransferTimeout(30'000);
    QNetworkReply *reply = network().get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, url] {
        reply->deleteLater();
        QImage image;
        if (reply->error() != QNetworkReply::NoError || !image.loadFromData(reply->readAll())) return;
        pictures.insert(url, image);
        fetched().insert(pictureKey(url), new QImage(image), qMax(1, int(image.sizeInBytes() / 1024)));
        layOut();
    });
}

// MARK: Selecting, copying and following links

int RichText::positionAt(const QPointF &point) const {
    return document.documentLayout()->hitTest(point, Qt::FuzzyHit);
}

void RichText::setHoveredLink(const QString &address) {
    if (address == link) return;
    link = address;
    setCursor(link.isEmpty() ? Qt::IBeamCursor : Qt::PointingHandCursor);
    emit hoveredLinkChanged();
}

void RichText::select(int from, int to) {
    if (from == anchor && to == cursor) return;
    anchor = from;
    cursor = to;
    update();
}

QString RichText::selectedText() const {
    if (anchor == cursor) return {};
    const int from = qMin(anchor, cursor), to = qMax(anchor, cursor);
    QString text;
    for (QTextBlock block = document.findBlock(from); block.isValid() && block.position() < to; block = block.next()) {
        if (block.position() > from) text += u'\n';
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const QTextFragment fragment = it.fragment();
            // The spaces that pad inline code aren't part of what was written.
            if (fragment.charFormat().boolProperty(CodeSpace)) continue;
            const int start = qMax(from, fragment.position()), end = qMin(to, fragment.position() + fragment.length());
            if (start < end) text += QStringView(fragment.text()).mid(start - fragment.position(), end - start);
        }
    }
    // Line breaks come out as separator characters, and pictures as placeholders.
    return text.replace(QChar::LineSeparator, u'\n').remove(QChar::ObjectReplacementCharacter);
}

void RichText::mousePressEvent(QMouseEvent *event) {
    forceActiveFocus(Qt::MouseFocusReason);
    pressedLink = document.documentLayout()->anchorAt(event->position());
    pressedDetails = detailsAt(event->position());
    const int position = positionAt(event->position());
    if (position < 0) {
        event->ignore();
        return;
    }
    selecting = true;
    if (event->modifiers() & Qt::ShiftModifier) select(anchor, position); else select(position, position);
    event->accept();
}

void RichText::mouseMoveEvent(QMouseEvent *event) {
    if (!selecting) return;
    const int position = positionAt(event->position());
    if (position >= 0) select(anchor, position);
}

void RichText::mouseReleaseEvent(QMouseEvent *event) {
    selecting = false;
    // A click on a link that didn't turn into a selection follows it.
    if (anchor == cursor && !pressedLink.isEmpty() && document.documentLayout()->anchorAt(event->position()) == pressedLink) {
        emit linkActivated(pressedLink);
    }
    pressedLink.clear();
    // A click on a folding section's summary line opens or closes it.
    const int section = pressedDetails;
    pressedDetails = -1;
    if (anchor == cursor && section >= 0 && detailsAt(event->position()) == section) {
        if (!toggled.remove(section)) toggled.insert(section);
        rebuild();
    }
}

void RichText::mouseDoubleClickEvent(QMouseEvent *event) {
    const int position = positionAt(event->position());
    if (position < 0) return;
    QTextCursor word(&document);
    word.setPosition(position);
    word.select(QTextCursor::WordUnderCursor);
    select(word.selectionStart(), word.selectionEnd());
    selecting = false;
    event->accept();
}

void RichText::hoverMoveEvent(QHoverEvent *event) {
    setHoveredLink(document.documentLayout()->anchorAt(event->position()));
    setCursor(!link.isEmpty() || detailsAt(event->position()) >= 0 ? Qt::PointingHandCursor : Qt::IBeamCursor);
}

void RichText::hoverLeaveEvent(QHoverEvent *) { setHoveredLink({}); }

void RichText::keyPressEvent(QKeyEvent *event) {
    if (event->matches(QKeySequence::Copy) && anchor != cursor) {
        QGuiApplication::clipboard()->setText(selectedText());
    } else if (event->matches(QKeySequence::SelectAll)) {
        select(0, qMax(0, document.characterCount() - 1));
    } else {
        QQuickItem::keyPressEvent(event);
        return;
    }
    event->accept();
}

void RichText::focusOutEvent(QFocusEvent *event) {
    // One selection at a time across the page: clicking into another comment lets go of this one's.
    select(0, 0);
    QQuickItem::focusOutEvent(event);
}
