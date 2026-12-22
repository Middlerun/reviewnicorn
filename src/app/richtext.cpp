#include "richtext.h"

#include "html.h"
#include "theme.h"

#include <litehtml.h>

#include <QBuffer>
#include <QCache>
#include <QClipboard>
#include <QFile>
#include <QImageReader>
#include <QFontMetricsF>
#include <QGuiApplication>
#include <QNetworkAccessManager>
#include <QMutex>
#include <QNetworkReply>
#include <QPainter>
#include <QPainterPath>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QSGImageNode>
#include <QSvgRenderer>

namespace {

/// How tall a strip is, and how far beyond the visible part strips are kept painted.
constexpr int StripHeight = 256;
constexpr qreal Margin = 384;

QNetworkAccessManager &network() {
    static QNetworkAccessManager manager;
    return manager;
}

/// Pictures already fetched, shared by every piece of text, up to 64 MB. When a pull request is loaded
/// again its text is made again, and a picture that had to be fetched a second time would leave a gap
/// until it arrived, moving everything below it. The lightbox reads them from another thread.
QMutex fetchedLock;
QCache<QString, QImage> &fetched() {
    static QCache<QString, QImage> cache(64 * 1024);
    return cache;
}

/// GitHub signs the addresses of pictures in private repositories, differently every time it is asked,
/// so the signature is left out of what a picture is remembered by.
QString pictureKey(const QUrl &url) {
    return url.toString(url.query().contains(QLatin1String("jwt=")) ? QUrl::RemoveQuery : QUrl::None);
}

QImage kept(const QUrl &url) {
    const QMutexLocker locker(&fetchedLock);
    const QImage *image = fetched().object(pictureKey(url));
    return image ? *image : QImage();
}

void keep(const QUrl &url, const QImage &image) {
    const QMutexLocker locker(&fetchedLock);
    fetched().insert(pictureKey(url), new QImage(image), qMax(1, int(image.sizeInBytes() / 1024)));
}

/// The frames of an animated picture, kept so that laying the text out again doesn't stop it.
struct Animation {
    QList<QImage> frames;
    QList<int> delays;
};

QCache<QString, Animation> &animations() {
    static QCache<QString, Animation> cache(64 * 1024);
    return cache;
}

/// The address of the first picture inside an element, or empty.
QString pictureIn(const litehtml::element::ptr &element) {
    if (!element) return {};
    if (qstrcmp(element->get_tagName(), "img") == 0) return QString::fromUtf8(element->get_attr("src", ""));
    for (const auto &child : element->children()) {
        if (const QString found = pictureIn(child); !found.isEmpty()) return found;
    }
    return {};
}

/// The picture a link is for: the one it shows, or the one its address plainly names.
QString pictureFor(const QString &address, const litehtml::element::ptr &anchor) {
    static const QRegularExpression imageFile(QStringLiteral("\\.(png|jpe?g|gif|webp)($|[?#])"), QRegularExpression::CaseInsensitiveOption);
    const QString shown = pictureIn(anchor);
    return !shown.isEmpty() ? shown : imageFile.match(address).hasMatch() ? address : QString();
}

QColor colorOf(const litehtml::web_color &color) { return QColor(color.red, color.green, color.blue, color.alpha); }
QRectF rectOf(const litehtml::position &box) { return QRectF(float(box.x), float(box.y), float(box.width), float(box.height)); }
/// Edges on whole pixels, so hairlines and flat fills come out crisp.
QRectF snapped(const QRectF &rect) {
    const qreal left = std::round(rect.left()), top = std::round(rect.top());
    return QRectF(left, top, std::round(rect.right()) - left, std::round(rect.bottom()) - top);
}

bool isRounded(const litehtml::border_radiuses &radius) {
    return float(radius.top_left_x) > 0 || float(radius.top_right_x) > 0 || float(radius.bottom_right_x) > 0 || float(radius.bottom_left_x) > 0;
}

QPainterPath roundedPath(const QRectF &r, const litehtml::border_radiuses &radius) {
    const qreal tl = float(radius.top_left_x), tr = float(radius.top_right_x), br = float(radius.bottom_right_x), bl = float(radius.bottom_left_x);
    QPainterPath path;
    path.moveTo(r.left() + tl, r.top());
    path.lineTo(r.right() - tr, r.top());
    if (tr > 0) path.arcTo(r.right() - 2 * tr, r.top(), 2 * tr, 2 * tr, 90, -90);
    path.lineTo(r.right(), r.bottom() - br);
    if (br > 0) path.arcTo(r.right() - 2 * br, r.bottom() - 2 * br, 2 * br, 2 * br, 0, -90);
    path.lineTo(r.left() + bl, r.bottom());
    if (bl > 0) path.arcTo(r.left(), r.bottom() - 2 * bl, 2 * bl, 2 * bl, 270, -90);
    path.lineTo(r.left(), r.top() + tl);
    if (tl > 0) path.arcTo(r.left(), r.top(), 2 * tl, 2 * tl, 180, -90);
    path.closeSubpath();
    return path;
}

/// The bundled line icon for an alert title, in the colour GitHub gives that kind of alert.
QImage alertIcon(const QString &name) {
    static const QHash<QString, QPair<QString, QString>> colors{
        {"lightbulb", {"#1a7f37", "#3fb950"}},
        {"info", {"#0969da", "#4493f8"}},
        {"triangle-alert", {"#9a6700", "#d29922"}},
        {"circle-alert", {"#8250df", "#ab7df8"}},
        {"octagon-x", {"#cf222e", "#f85149"}},
    };
    const auto pair = colors.value(name);
    const QString color = Theme::shared().dark ? pair.second : pair.first;
    QByteArray svg;
    QFile file(QStringLiteral(":/qt/qml/Reviewnicorn/icons/%1.svg").arg(name));
    if (file.open(QIODevice::ReadOnly)) svg = file.readAll();
    svg.replace("currentColor", color.toLatin1());
    const QSize target(32, 32);
    QImage image(target, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QSvgRenderer renderer(svg);
    QPainter painter(&image);
    renderer.render(&painter, QRectF(QPointF(0, 0), QSizeF(target)));
    return image;
}

/// Holds the painter to the clipping litehtml asks for, for as long as it lives.
class Clipped {
public:
    Clipped(QPainter *painter, const litehtml::clipping *clip) : painter(painter) {
        painter->save();
        for (; clip; clip = clip->parent()) {
            QRectF box = rectOf(clip->pos());
            if (!clip->clips_x()) { box.setLeft(-1e6); box.setRight(1e6); }
            if (!clip->clips_y()) { box.setTop(-1e6); box.setBottom(1e6); }
            if (isRounded(clip->radius())) painter->setClipPath(roundedPath(box, clip->radius()), Qt::IntersectClip);
            else painter->setClipRect(box, Qt::IntersectClip);
        }
    }
    ~Clipped() { painter->restore(); }

private:
    QPainter *painter;
};

QPainter *painterOf(litehtml::uint_ptr handle) { return reinterpret_cast<QPainter *>(handle); }

struct Face {
    QFont font;
    qreal ascent = 0;
};

/// A stylesheet is parsed once and shared by every piece of text that uses it.
std::shared_ptr<litehtml::css> parsed(const QString &text, litehtml::cascade_scope scope) {
    auto sheet = std::make_shared<litehtml::css>();
    sheet->set_cascade_scope(scope);
    sheet->parse_css_stylesheet(text.toStdString(), "", nullptr);
    sheet->sort_selectors();
    return sheet;
}

std::shared_ptr<litehtml::css> builtInStyles() {
    static const auto sheet = parsed(QString::fromUtf8(litehtml::master_css), litehtml::cascade_scope_user_agent);
    return sheet;
}

/// GitHub's Markdown stylesheet for the current theme, with this app's fonts and colours laid over it.
std::shared_ptr<litehtml::css> gitHubStyles(int pixelSize) {
    const Theme &theme = Theme::shared();
    const QString key = QStringLiteral("%1|%2|%3|%4").arg(theme.dark).arg(pixelSize).arg(theme.accent.name(), theme.text.name());
    static QHash<QString, std::shared_ptr<litehtml::css>> sheets;
    if (const auto found = sheets.constFind(key); found != sheets.constEnd()) return *found;
    QFile file(theme.dark ? QStringLiteral(":/qt/qml/Reviewnicorn/resources/github-markdown-dark.css")
                          : QStringLiteral(":/qt/qml/Reviewnicorn/resources/github-markdown-light.css"));
    file.open(QIODevice::ReadOnly);
    QString text = QString::fromUtf8(file.readAll());
    text += QStringLiteral(
        "html, body { margin: 0; padding: 0; background: transparent; }"
        ".markdown-body { font-size: %1px; font-family: \"%2\"; color: %3; background-color: transparent; }"
        ".markdown-body code, .markdown-body tt, .markdown-body pre, .markdown-body kbd, .markdown-body samp { font-family: \"%4\"; }"
        // Long lines of code wrap: there is no sideways scrolling inside a comment.
        ".markdown-body pre, .markdown-body pre code { white-space: pre-wrap; word-wrap: break-word; overflow: visible; }"
        ".markdown-body a { color: %5; }"
        ".markdown-body img { max-width: 100%; height: auto; }"
        // GitHub draws no line under a heading that opens a comment.
        ".markdown-body > h1:first-child, .markdown-body > h2:first-child { border-bottom: none; padding-bottom: 0; }"
        // The summary line of a folding section (Html::fold).
        ".markdown-body a.fold, .markdown-body a.fold:hover { color: %3; text-decoration: none; cursor: pointer; }"
        ".markdown-body .markdown-alert-title img { vertical-align: middle; }"
        // GitHub gives sub/sup line-height 0; litehtml then collapses every line inside one to no height.
        ".markdown-body sub, .markdown-body sup { line-height: 2; }"
        "::selection { background-color: %6; color: %3; }")
            .arg(pixelSize).arg(QGuiApplication::font().family(), theme.text.name(), theme.monoFamily(), theme.accent.name(),
                 theme.textSelection.name(QColor::HexArgb).replace(1, 2, QString()) + theme.textSelection.name(QColor::HexArgb).mid(1, 2));
    const auto sheet = parsed(text, litehtml::cascade_scope_user);
    sheets.insert(key, sheet);
    return sheet;
}

} // namespace

// MARK: What litehtml draws through

class RichText::Page : public litehtml::document_container {
public:
    explicit Page(RichText *owner) : owner(owner) {}
    ~Page() override {
        // A picture still on its way would otherwise call back into a page that is gone.
        for (const QPointer<QNetworkReply> &reply : std::as_const(replies)) {
            if (!reply) continue;
            QObject::disconnect(reply, nullptr, owner, nullptr);
            reply->abort();
            reply->deleteLater();
        }
        // The document lets go of its fonts as it goes, so it goes first.
        document.reset();
    }

    RichText *owner;
    litehtml::document::ptr document;
    QList<QPointer<QNetworkReply>> replies;

    struct Picture {
        QUrl url;
        QImage image;
        /// The picture at the size it was last drawn, in device pixels.
        QImage scaled;
        QList<QImage> frames;
        QList<int> delays;
        int frame = 0;
        int elapsed = 0;
    };
    std::vector<Picture> pictures;

    bool hasAnimation() const {
        for (const Picture &picture : pictures) {
            if (picture.frames.size() > 1) return true;
        }
        return false;
    }
    bool advanceAnimations(int milliseconds) {
        bool changed = false;
        for (Picture &picture : pictures) {
            if (picture.frames.size() < 2) continue;
            picture.elapsed += milliseconds;
            while (picture.elapsed >= picture.delays.value(picture.frame, 100)) {
                picture.elapsed -= picture.delays.value(picture.frame, 100);
                picture.frame = (picture.frame + 1) % int(picture.frames.size());
                picture.image = picture.frames.at(picture.frame);
                picture.scaled = QImage();
                changed = true;
            }
        }
        return changed;
    }

    // Fonts and text

    litehtml::uint_ptr create_font(const litehtml::font_description &wanted, const litehtml::document *, litehtml::font_metrics *metrics) override {
        auto *face = new Face;
        QStringList families;
        for (QString name : QString::fromStdString(wanted.family).split(u',')) {
            name = name.trimmed().remove(u'"').remove(u'\'');
            if (name == QLatin1String("monospace") || name == QLatin1String("ui-monospace")) families << Theme::shared().monoFamily();
            else if (name == QLatin1String("sans-serif") || name == QLatin1String("system-ui") || name.startsWith(QLatin1String("-apple"))) families << QGuiApplication::font().family();
            else if (!name.isEmpty()) families << name;
        }
        face->font = QGuiApplication::font();
        if (!families.isEmpty()) face->font.setFamilies(families);
        face->font.setPixelSize(qMax(1, qRound(float(wanted.size))));
        face->font.setWeight(QFont::Weight(qBound(100, wanted.weight, 900)));
        face->font.setItalic(wanted.style == litehtml::font_style_italic);
        face->font.setUnderline(wanted.decoration_line & litehtml::text_decoration_line_underline);
        face->font.setStrikeOut(wanted.decoration_line & litehtml::text_decoration_line_line_through);
        const QFontMetricsF measured(face->font);
        face->ascent = std::round(measured.ascent());
        if (metrics) {
            metrics->font_size = wanted.size;
            metrics->ascent = float(face->ascent);
            metrics->descent = float(std::round(measured.descent()));
            metrics->height = metrics->ascent + metrics->descent;
            metrics->x_height = float(measured.xHeight());
            metrics->ch_width = float(measured.horizontalAdvance(u'0'));
            // Spaces are drawn too, so that underlines and the selection highlight run through them.
            metrics->draw_spaces = true;
            metrics->sub_shift = wanted.size / 5;
            metrics->super_shift = wanted.size / 3;
        }
        return reinterpret_cast<litehtml::uint_ptr>(face);
    }
    void delete_font(litehtml::uint_ptr font) override { delete reinterpret_cast<Face *>(font); }
    litehtml::pixel_t text_width(const char *text, litehtml::uint_ptr font) override {
        // Whole pixels: words are drawn one at a time, each starting on a pixel, so fractional widths
        // would make the gaps between them uneven.
        return float(std::round(QFontMetricsF(reinterpret_cast<Face *>(font)->font).horizontalAdvance(QString::fromUtf8(text))));
    }
    void draw_text(litehtml::uint_ptr handle, const char *text, const litehtml::draw_text_opt &options) override {
        const Face *face = reinterpret_cast<Face *>(options.font);
        QPainter *painter = painterOf(handle);
        const Clipped clipped(painter, options.clip);
        painter->setFont(face->font);
        painter->setPen(colorOf(options.color));
        painter->drawText(QPointF(std::round(float(options.pos.x)), std::round(float(options.pos.y)) + face->ascent), QString::fromUtf8(text));
    }
    litehtml::pixel_t pt_to_px(float points) const override { return points * 96 / 72; }
    litehtml::pixel_t get_default_font_size() const override { return owner->size; }
    const char *get_default_font_name() const override { return "sans-serif"; }
    void transform_text(std::string &text, litehtml::text_transform transform) override {
        const QString original = QString::fromStdString(text);
        if (transform == litehtml::text_transform_uppercase) text = original.toUpper().toStdString();
        else if (transform == litehtml::text_transform_lowercase) text = original.toLower().toStdString();
    }

    // Shapes

    void draw_list_marker(litehtml::uint_ptr handle, const litehtml::list_marker &marker, const litehtml::clipping *clip) override {
        QPainter *painter = painterOf(handle);
        const Clipped clipped(painter, clip);
        painter->setRenderHint(QPainter::Antialiasing);
        const QRectF box = rectOf(marker.pos);
        if (marker.marker_type == litehtml::list_style_type_square) {
            painter->fillRect(snapped(box), colorOf(marker.color));
        } else if (marker.marker_type == litehtml::list_style_type_circle) {
            painter->setPen(QPen(colorOf(marker.color), 1));
            painter->setBrush(Qt::NoBrush);
            painter->drawEllipse(box.adjusted(0.5, 0.5, -0.5, -0.5));
        } else {
            painter->setPen(Qt::NoPen);
            painter->setBrush(colorOf(marker.color));
            painter->drawEllipse(box);
        }
    }
    void draw_solid_fill(litehtml::uint_ptr handle, const litehtml::background_layer &layer, const litehtml::web_color &color, const litehtml::clipping *clip) override {
        if (color.alpha == 0) return;
        QPainter *painter = painterOf(handle);
        const Clipped clipped(painter, clip);
        if (isRounded(layer.border_radius)) {
            painter->setRenderHint(QPainter::Antialiasing);
            painter->fillPath(roundedPath(snapped(rectOf(layer.border_box)), layer.border_radius), colorOf(color));
        } else {
            painter->setRenderHint(QPainter::Antialiasing, false);
            painter->fillRect(snapped(rectOf(layer.border_box)), colorOf(color));
        }
    }
    void draw_linear_gradient(litehtml::uint_ptr, const litehtml::background_layer &, const litehtml::background_layer::linear_gradient &, const litehtml::clipping *) override {}
    void draw_radial_gradient(litehtml::uint_ptr, const litehtml::background_layer &, const litehtml::background_layer::radial_gradient &, const litehtml::clipping *) override {}
    void draw_conic_gradient(litehtml::uint_ptr, const litehtml::background_layer &, const litehtml::background_layer::conic_gradient &, const litehtml::clipping *) override {}
    void draw_borders(litehtml::uint_ptr handle, const litehtml::borders &borders, const litehtml::position &position, bool, const litehtml::clipping *clip) override {
        QPainter *painter = painterOf(handle);
        const Clipped clipped(painter, clip);
        const QRectF box = snapped(rectOf(position));
        const auto shown = [](const litehtml::border &side) {
            return float(side.width) > 0 && side.style != litehtml::border_style_none && side.style != litehtml::border_style_hidden;
        };
        if (isRounded(borders.radius) && shown(borders.top) && shown(borders.bottom) && shown(borders.left) && shown(borders.right)) {
            // An outline of one width and colour all round, which is all GitHub's stylesheet rounds.
            const qreal wide = float(borders.top.width);
            painter->setRenderHint(QPainter::Antialiasing);
            painter->setPen(QPen(colorOf(borders.top.color), wide));
            painter->setBrush(Qt::NoBrush);
            painter->drawPath(roundedPath(box.adjusted(wide / 2, wide / 2, -wide / 2, -wide / 2), borders.radius));
            return;
        }
        painter->setRenderHint(QPainter::Antialiasing, false);
        const auto side = [&](const litehtml::border &edge, const QRectF &rect) {
            if (shown(edge)) painter->fillRect(rect, colorOf(edge.color));
        };
        const auto wide = [](const litehtml::border &edge) { return qMax<qreal>(1, std::round(float(edge.width))); };
        side(borders.top, QRectF(box.left(), box.top(), box.width(), wide(borders.top)));
        side(borders.bottom, QRectF(box.left(), box.bottom() - wide(borders.bottom), box.width(), wide(borders.bottom)));
        side(borders.left, QRectF(box.left(), box.top(), wide(borders.left), box.height()));
        side(borders.right, QRectF(box.right() - wide(borders.right), box.top(), wide(borders.right), box.height()));
    }
    void draw_combobox_marker(litehtml::uint_ptr, const litehtml::position &, const litehtml::web_color &, const litehtml::clipping *) override {}
    void draw_checkbox_marker(litehtml::uint_ptr handle, const litehtml::position &position, const litehtml::web_color &color, const litehtml::clipping *clip) override {
        QPainter *painter = painterOf(handle);
        const Clipped clipped(painter, clip);
        const QRectF box = rectOf(position);
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setPen(QPen(colorOf(color), qMax(1.5, box.width() / 7), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter->setBrush(Qt::NoBrush);
        QPainterPath tick;
        tick.moveTo(box.left() + box.width() * 0.22, box.top() + box.height() * 0.52);
        tick.lineTo(box.left() + box.width() * 0.43, box.top() + box.height() * 0.72);
        tick.lineTo(box.left() + box.width() * 0.78, box.top() + box.height() * 0.3);
        painter->drawPath(tick);
    }

    // Pictures

    litehtml::uint_ptr load_image(const std::string &source, const std::string &, bool) override {
        const QUrl url(QString::fromStdString(source));
        for (size_t index = 0; index < pictures.size(); ++index) {
            if (pictures[index].url == url) return index + 1;
        }
        const bool alert = url.scheme() == QLatin1String("alert");
        Picture picture{url, alert ? alertIcon(url.path()) : kept(url), {}, {}, {}, 0, 0};
        if (!alert) {
            if (const Animation *animation = animations().object(pictureKey(url)); animation && animation->frames.size() > 1) {
                picture.frames = animation->frames;
                picture.delays = animation->delays;
                picture.image = picture.frames.first();
            }
        }
        pictures.push_back(picture);
        if (picture.image.isNull() && (url.scheme() == QLatin1String("https") || url.scheme() == QLatin1String("http"))) fetch(url);
        return pictures.size();
    }
    void get_image_size(litehtml::uint_ptr id, litehtml::size &size) override {
        // One that hasn't arrived takes no room; the text is laid out again when it does.
        const QImage &image = pictures[id - 1].image;
        size.width = image.width();
        size.height = image.height();
    }
    void draw_image(litehtml::uint_ptr handle, const litehtml::background_layer &layer, litehtml::uint_ptr id, const litehtml::clipping *clip) override {
        Picture &picture = pictures[id - 1];
        if (picture.image.isNull()) return;
        QPainter *painter = painterOf(handle);
        const Clipped clipped(painter, clip);
        const QRectF box = snapped(rectOf(layer.origin_box));
        // Scaled down smoothly once and kept; left to the painter each time, a large screenshot drawn
        // small comes out jagged.
        const qreal ratio = painter->device()->devicePixelRatioF() * painter->worldTransform().m11();
        const QSize pixels(qMax(1, qRound(box.width() * ratio)), qMax(1, qRound(box.height() * ratio)));
        if (picture.scaled.size() != pixels) {
            picture.scaled = pixels.width() < picture.image.width() ? picture.image.scaled(pixels, Qt::IgnoreAspectRatio, Qt::SmoothTransformation) : picture.image;
        }
        painter->setRenderHint(QPainter::SmoothPixmapTransform);
        painter->drawImage(box, picture.scaled);
    }
    void fetch(const QUrl &url) {
        QNetworkRequest request(url);
        request.setRawHeader("User-Agent", "Reviewnicorn");
        request.setTransferTimeout(30'000);
        QNetworkReply *reply = network().get(request);
        replies.append(reply);
        QObject::connect(reply, &QNetworkReply::finished, owner, [this, reply, url] {
            reply->deleteLater();
            if (reply->error() != QNetworkReply::NoError) return;
            const QByteArray data = reply->readAll();
            QImageReader reader;
            QBuffer buffer;
            buffer.setData(data);
            buffer.open(QIODevice::ReadOnly);
            reader.setDevice(&buffer);
            reader.setDecideFormatFromContent(true);
            QImage image = reader.read();
            if (image.isNull()) return;
            Animation animation;
            animation.frames.append(image);
            animation.delays.append(qMax(20, reader.nextImageDelay()));
            while (reader.canRead()) {
                const QImage frame = reader.read();
                if (frame.isNull()) break;
                animation.frames.append(frame);
                animation.delays.append(qMax(20, reader.nextImageDelay()));
            }
            keep(url, image);
            qint64 bytes = 0;
            for (const QImage &frame : std::as_const(animation.frames)) bytes += frame.sizeInBytes();
            if (animation.frames.size() > 1) {
                animations().insert(pictureKey(url), new Animation(animation), qMax(1, int(bytes / 1024)));
            } else {
                animation.frames.clear();
                animation.delays.clear();
            }
            for (Picture &picture : pictures) {
                if (picture.url != url) continue;
                picture.image = image;
                if (!animation.frames.isEmpty()) {
                    picture.frames = animation.frames;
                    picture.delays = animation.delays;
                    picture.frame = 0;
                    picture.elapsed = 0;
                    picture.scaled = QImage();
                }
            }
            // The room it takes was worked out without it.
            if (document) document->invalidate_layout_cache();
            owner->layOut();
            owner->startAnimations();
        });
    }

    // The rest

    void set_caption(const char *) override {}
    void set_base_url(const char *) override {}
    void link(const std::shared_ptr<litehtml::document> &, const litehtml::element::ptr &) override {}
    void on_anchor_click(const char *address, const litehtml::element::ptr &anchor) override {
        // Not acted on here: following a link can end with this page being made again.
        const QString link = QString::fromUtf8(address), image = pictureFor(link, anchor);
        QMetaObject::invokeMethod(owner, [target = owner, link, image] { target->follow(link, image); }, Qt::QueuedConnection);
    }
    void on_mouse_event(const litehtml::element::ptr &, litehtml::mouse_event) override {}
    void set_cursor(const char *cursor) override {
        const QByteArray name(cursor);
        owner->setCursor(name == "pointer" ? Qt::PointingHandCursor : name == "text" ? Qt::IBeamCursor : Qt::ArrowCursor);
    }
    void import_css(std::string &, const std::string &, std::string &) override {}
    void get_viewport(litehtml::position &viewport) const override { viewport = litehtml::position(0, 0, float(owner->width()), 1e6f); }
    litehtml::element::ptr create_element(const char *, const litehtml::string_map &, const std::shared_ptr<litehtml::document> &) override { return nullptr; }
    void get_media_features(litehtml::media_features &media) const override {
        media.type = litehtml::media_type_screen;
        media.width = float(owner->width());
        media.height = 1000;
        media.device_width = 1920;
        media.device_height = 1080;
        media.color = 8;
        media.monochrome = 0;
        media.color_index = 256;
        media.resolution = 96;
    }
    void get_language(std::string &language, std::string &culture) const override {
        language = "en";
        culture.clear();
    }
    void on_selection_change() override { owner->repaintAll(); }
};

// MARK: The item

RichText::RichText(QQuickItem *parent) : QQuickItem(parent) {
    setFlag(ItemHasContents);
    setAcceptedMouseButtons(Qt::LeftButton | Qt::RightButton);
    setAcceptHoverEvents(true);
    // Colours come from the stylesheet, which is chosen by theme.
    connect(&Theme::shared(), &Theme::changed, this, &RichText::rebuild);
    animationTimer.setInterval(30);
    connect(&animationTimer, &QTimer::timeout, this, [this] {
        if (page && page->advanceAnimations(30)) repaintAll();
    });
}

RichText::~RichText() = default;

QImage RichText::fetchedPicture(const QUrl &url) { return kept(url); }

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
    // The old page's pictures are in the shared store, so the new one has them at once.
    auto next = std::make_unique<Page>(this);
    const QString whole = QStringLiteral("<html><body><div class=\"markdown-body\">") + Html::fold(source, toggled) + QStringLiteral("</div></body></html>");
    next->document = litehtml::document::createFromString(whole.toStdString().c_str(), next.get(), builtInStyles(), gitHubStyles(size));
    page = std::move(next);
    layOut();
    startAnimations();
}

void RichText::startAnimations() {
    const bool wanted = page && page->hasAnimation();
    if (wanted && !animationTimer.isActive()) animationTimer.start();
    else if (!wanted && animationTimer.isActive()) animationTimer.stop();
}

void RichText::layOut() {
    if (!page || width() <= 0) return;
    page->document->render(float(width()));
    setImplicitHeight(std::ceil(float(page->document->height())));
    repaintAll();
    checkVisible();
}

void RichText::geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry) {
    QQuickItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.width() != oldGeometry.width()) layOut();
    else checkVisible();
}

void RichText::itemChange(ItemChange change, const ItemChangeData &data) {
    QQuickItem::itemChange(change, data);
    if (change == ItemSceneChange || change == ItemParentHasChanged || change == ItemVisibleHasChanged) watch();
    if (change == ItemDevicePixelRatioHasChanged) repaintAll();
}

void RichText::componentComplete() {
    QQuickItem::componentComplete();
    watch();
}

// MARK: Painting only what is in view

void RichText::watch() {
    for (const QMetaObject::Connection &connection : std::as_const(watching)) disconnect(connection);
    watching.clear();
    viewport = nullptr;
    // Anything between here and the scrolling area can move this without it being told, so all are followed.
    // They are followed all the way up, because where this lands on the screen matters too (see nudge).
    for (QQuickItem *item = this; item; item = item->parentItem()) {
        if (!viewport && item->inherits("QQuickFlickable")) {
            viewport = item;
            watching << connect(item, &QQuickItem::widthChanged, this, &RichText::checkVisible)
                     << connect(item, &QQuickItem::heightChanged, this, &RichText::checkVisible);
        }
        watching << connect(item, &QQuickItem::xChanged, this, &RichText::checkVisible)
                 << connect(item, &QQuickItem::yChanged, this, &RichText::checkVisible);
    }
    checkVisible();
}

void RichText::checkVisible() {
    const int count = int(std::ceil(height() / StripHeight));
    int first = 0, last = count - 1;
    if (viewport) {
        const QRectF seen = mapRectFromItem(viewport, QRectF(0, 0, viewport->width(), viewport->height()));
        first = qMax(0, int(std::floor((seen.top() - Margin) / StripHeight)));
        last = qMin(count - 1, int(std::floor((seen.bottom() + Margin) / StripHeight)));
    }
    QPointF shift;
    if (window()) {
        const qreal ratio = window()->effectiveDevicePixelRatio();
        const QPointF onScreen = mapToScene(QPointF(0, 0)) * ratio;
        shift = QPointF(std::round(onScreen.x()) - onScreen.x(), std::round(onScreen.y()) - onScreen.y()) / ratio;
    }
    if (first == firstStrip && last == lastStrip && shift == nudge) return;
    firstStrip = first;
    lastStrip = last;
    nudge = shift;
    update();
}

void RichText::repaint(const QRectF &area) {
    for (int index = qMax(0, int(std::floor(area.top() / StripHeight))); index <= int(std::floor(area.bottom() / StripHeight)); ++index) stale.insert(index);
    update();
}

void RichText::repaintAll() {
    allStale = true;
    update();
}

QImage RichText::strip(int index, qreal ratio) const {
    const QSize pixels(qMax(1, int(std::ceil(width() * ratio))), int(std::ceil(StripHeight * ratio)));
    QImage image(pixels, QImage::Format_ARGB32_Premultiplied);
    image.setDevicePixelRatio(ratio);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::TextAntialiasing);
    painter.translate(0, -index * StripHeight);
    const litehtml::position clip(0, index * StripHeight, float(width()), StripHeight);
    page->document->draw(reinterpret_cast<litehtml::uint_ptr>(&painter), 0, 0, &clip);
    return image;
}

namespace {
/// The strips on screen, by number, so that scrolling and selecting only make the ones that changed.
struct Strips : QSGTransformNode {
    QHash<int, QSGImageNode *> shown;
    qreal ratio = 0;
    qreal width = 0;
};
} // namespace

QSGNode *RichText::updatePaintNode(QSGNode *old, UpdatePaintNodeData *) {
    auto *strips = static_cast<Strips *>(old);
    if (!page || width() <= 0 || height() <= 0) {
        delete strips;
        return nullptr;
    }
    if (!strips) strips = new Strips;
    const qreal ratio = window()->effectiveDevicePixelRatio();
    if (ratio != strips->ratio || width() != strips->width) allStale = true;
    strips->ratio = ratio;
    strips->width = width();
    QMatrix4x4 onPixels;
    onPixels.translate(nudge.x(), nudge.y());
    strips->setMatrix(onPixels);
    for (auto it = strips->shown.begin(); it != strips->shown.end();) {
        if (allStale || stale.contains(it.key()) || it.key() < firstStrip || it.key() > lastStrip) {
            delete it.value();
            it = strips->shown.erase(it);
        } else {
            ++it;
        }
    }
    allStale = false;
    stale.clear();
    for (int index = firstStrip; index <= lastStrip; ++index) {
        if (strips->shown.contains(index)) continue;
        const QImage image = strip(index, ratio);
        QSGImageNode *node = window()->createImageNode();
        node->setTexture(window()->createTextureFromImage(image, QQuickWindow::TextureHasAlphaChannel));
        node->setOwnsTexture(true);
        node->setFiltering(QSGTexture::Nearest);
        node->setRect(0, index * StripHeight, image.width() / ratio, image.height() / ratio);
        strips->appendChildNode(node);
        strips->shown.insert(index, node);
    }
    return strips;
}

// MARK: Selecting, copying, links and folding

void RichText::follow(const QString &address, const QString &image) {
    if (!address.startsWith(QLatin1String("details:"))) {
        emit linkActivated(address, image);
        return;
    }
    const int section = address.mid(8).toInt();
    if (!toggled.remove(section)) toggled.insert(section);
    rebuild();
}

namespace {
litehtml::mouse_modifiers modifiersOf(const QInputEvent *event) {
    std::uint32_t held = litehtml::mouse_modifier_none;
    if (event->modifiers() & Qt::ShiftModifier) held |= litehtml::mouse_modifier_shift;
    if (event->modifiers() & Qt::ControlModifier) held |= litehtml::mouse_modifier_ctrl;
    return static_cast<litehtml::mouse_modifiers>(held);
}
} // namespace

void RichText::mousePressEvent(QMouseEvent *event) {
    if (!page) return;
    const QPointF at = event->position();
    if (event->button() == Qt::RightButton) {
        // A menu for the link or picture under the pointer; anywhere else the click is left for others.
        page->document->on_mouse_over(float(at.x()), float(at.y()), float(at.x()), float(at.y()), litehtml::mouse_modifier_none,
                                      [this](const litehtml::position &box) { repaint(rectOf(box)); });
        QString link, image;
        for (auto element = std::const_pointer_cast<litehtml::element>(page->document->get_over_element()); element; element = element->parent()) {
            if (qstrcmp(element->get_tagName(), "img") == 0 && image.isEmpty()) image = QString::fromUtf8(element->get_attr("src", ""));
            if (qstrcmp(element->get_tagName(), "a") != 0 || !element->get_attr("href")) continue;
            link = QString::fromUtf8(element->get_attr("href"));
            if (image.isEmpty()) image = pictureFor(link, element);
            break;
        }
        if ((link.isEmpty() && image.isEmpty()) || link.startsWith(QLatin1String("details:"))) {
            event->ignore();
            return;
        }
        emit linkMenuRequested(link, image, at.x(), at.y());
        event->accept();
        return;
    }
    forceActiveFocus(Qt::MouseFocusReason);
    page->document->on_lbutton_down(float(at.x()), float(at.y()), float(at.x()), float(at.y()), modifiersOf(event),
                                    [this](const litehtml::position &box) { repaint(rectOf(box)); });
    event->accept();
}

void RichText::mouseMoveEvent(QMouseEvent *event) {
    if (!page || !(event->buttons() & Qt::LeftButton)) return;
    const QPointF at = event->position();
    page->document->on_mouse_over(float(at.x()), float(at.y()), float(at.x()), float(at.y()), modifiersOf(event),
                                  [this](const litehtml::position &box) { repaint(rectOf(box)); });
}

void RichText::mouseReleaseEvent(QMouseEvent *event) {
    if (!page || event->button() != Qt::LeftButton) return;
    const QPointF at = event->position();
    page->document->on_lbutton_up(float(at.x()), float(at.y()), float(at.x()), float(at.y()), modifiersOf(event),
                                  [this](const litehtml::position &box) { repaint(rectOf(box)); });
}

void RichText::mouseDoubleClickEvent(QMouseEvent *event) {
    if (!page || event->button() != Qt::LeftButton) return;
    const QPointF at = event->position();
    page->document->on_lbutton_double_click(float(at.x()), float(at.y()), float(at.x()), float(at.y()), modifiersOf(event),
                                            [this](const litehtml::position &box) { repaint(rectOf(box)); });
    event->accept();
}

void RichText::hoverMoveEvent(QHoverEvent *event) {
    if (!page) return;
    const QPointF at = event->position();
    page->document->on_mouse_over(float(at.x()), float(at.y()), float(at.x()), float(at.y()), litehtml::mouse_modifier_none,
                                  [this](const litehtml::position &box) { repaint(rectOf(box)); });
}

void RichText::hoverLeaveEvent(QHoverEvent *) {
    if (page) page->document->on_mouse_leave([this](const litehtml::position &box) { repaint(rectOf(box)); });
}

void RichText::keyPressEvent(QKeyEvent *event) {
    const QString selected = page ? QString::fromStdString(page->document->get_selection()) : QString();
    if (event->matches(QKeySequence::Copy) && !selected.isEmpty()) {
        QGuiApplication::clipboard()->setText(selected);
    } else if (event->matches(QKeySequence::SelectAll) && page) {
        page->document->select_all_text([this](const litehtml::position &box) { repaint(rectOf(box)); });
    } else {
        QQuickItem::keyPressEvent(event);
        return;
    }
    event->accept();
}

void RichText::focusOutEvent(QFocusEvent *event) {
    // One selection at a time across the page: clicking into another comment lets go of this one's.
    if (page) page->document->clear_selection([this](const litehtml::position &box) { repaint(rectOf(box)); });
    QQuickItem::focusOutEvent(event);
}
