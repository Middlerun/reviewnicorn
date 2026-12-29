#include "imageproviders.h"

#include "richtext.h"
#include "safeimage.h"

#include <QCoreApplication>
#include <QFile>
#include <QHash>
#include <QMutex>
#include <QPainter>
#include <QPointer>
#include <QPainterPath>
#include <QSvgRenderer>
#include <QUrl>
#include <QUrlQuery>

QImage IconProvider::requestImage(const QString &id, QSize *size, const QSize &requestedSize) {
    const QString name = id.section(u'/', 0, 0);
    const QString color = id.section(u'/', 1, 1);
    QFile file(QStringLiteral(":/qt/qml/Reviewnicorn/icons/%1.svg").arg(name));
    const QSize target = requestedSize.isValid() && !requestedSize.isEmpty() ? requestedSize : QSize(32, 32);
    QImage image(target, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    if (size) *size = target;
    if (!file.open(QIODevice::ReadOnly)) {
        qWarning("no icon named %s", qPrintable(name));
        return image;
    }
    QByteArray svg = file.readAll();
    svg.replace("currentColor", "#" + color.toLatin1());
    QSvgRenderer renderer(svg);
    QPainter painter(&image);
    renderer.render(&painter, QRectF(QPointF(0, 0), QSizeF(target)));
    return image;
}

namespace {

/// Avatars already fetched this run, by URL. Touched from the image loader's thread and the main thread.
QMutex cacheMutex;
QHash<QString, QImage> cache;

QImage circle(const QImage &source, int side) {
    QImage result(side, side, QImage::Format_ARGB32_Premultiplied);
    result.fill(Qt::transparent);
    if (source.isNull()) return result;
    QPainter painter(&result);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    QPainterPath path;
    path.addEllipse(0, 0, side, side);
    painter.setClipPath(path);
    painter.drawImage(QRect(0, 0, side, side), source);
    return result;
}

class AvatarResponse : public QQuickImageResponse {
public:
    AvatarResponse(const QString &url, int side) {
        {
            QMutexLocker lock(&cacheMutex);
            if (const auto found = cache.constFind(url); found != cache.constEnd()) {
                image = *found;
                QMetaObject::invokeMethod(this, &QQuickImageResponse::finished, Qt::QueuedConnection);
                return;
            }
        }
        // The network lives on the main thread, and so does the reply: it is read there, and only the finished
        // picture is handed back to this response, which lives on the image-loading thread and may be gone by then.
        QPointer<AvatarResponse> self(this);
        QMetaObject::invokeMethod(qApp, [self, url, side] {
            if (!self) return;
            QUrl address(url);
            QUrlQuery query(address);
            query.removeAllQueryItems(QStringLiteral("s"));
            query.addQueryItem(QStringLiteral("s"), QString::number(side));
            address.setQuery(query);
            if (!SafeImage::allowed(address, SafeImage::UrlPolicy::GithubHosts)) {
                QMetaObject::invokeMethod(self.data(), [self] {
                    if (self) emit self->finished();
                }, Qt::QueuedConnection);
                return;
            }
            auto *fetcher = new SafeImage::Fetcher(address, SafeImage::UrlPolicy::GithubHosts,
                [self, url, side](const SafeImage::Decoded &decoded) {
                    const QImage picture = circle(decoded.image, side);
                    if (!decoded.isNull()) {
                        QMutexLocker lock(&cacheMutex);
                        cache.insert(url, picture);
                    }
                    if (!self) return;
                    QMetaObject::invokeMethod(self.data(), [self, picture] {
                        if (!self) return;
                        self->image = picture;
                        emit self->finished();
                    }, Qt::QueuedConnection);
                }, qApp);
            fetcher->start();
        });
    }

    QQuickTextureFactory *textureFactory() const override { return QQuickTextureFactory::textureFactoryForImage(image); }

private:
    QImage image;
};

class PictureResponse : public QQuickImageResponse {
public:
    explicit PictureResponse(const QUrl &url) {
        const QImage cached = RichText::fetchedPicture(url);
        if (!cached.isNull()) {
            image = cached;
            QMetaObject::invokeMethod(this, &QQuickImageResponse::finished, Qt::QueuedConnection);
            return;
        }
        QPointer<PictureResponse> self(this);
        QMetaObject::invokeMethod(qApp, [self, url] {
            if (!self) return;
            if (!SafeImage::allowed(url, SafeImage::UrlPolicy::PublicHttps)) {
                QMetaObject::invokeMethod(self.data(), [self] {
                    if (self) emit self->finished();
                }, Qt::QueuedConnection);
                return;
            }
            auto *fetcher = new SafeImage::Fetcher(url, SafeImage::UrlPolicy::PublicHttps,
                [self, url](const SafeImage::Decoded &decoded) {
                    if (!decoded.isNull()) RichText::rememberPicture(url, decoded.image);
                    const QImage picture = decoded.image;
                    if (!self) return;
                    QMetaObject::invokeMethod(self.data(), [self, picture] {
                        if (!self) return;
                        self->image = picture;
                        emit self->finished();
                    }, Qt::QueuedConnection);
                }, qApp);
            fetcher->start();
        });
    }

    QQuickTextureFactory *textureFactory() const override { return QQuickTextureFactory::textureFactoryForImage(image); }

private:
    QImage image;
};

} // namespace

QQuickImageResponse *AvatarProvider::requestImageResponse(const QString &id, const QSize &requestedSize) {
    const int side = requestedSize.width() > 0 ? requestedSize.width() : 64;
    return new AvatarResponse(QUrl::fromPercentEncoding(id.toUtf8()), side);
}

// MARK: Pictures from descriptions and comments

QQuickImageResponse *PictureProvider::requestImageResponse(const QString &id, const QSize &) {
    return new PictureResponse(QUrl(QUrl::fromPercentEncoding(id.toUtf8())));
}
