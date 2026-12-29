#pragma once

#include <QQuickAsyncImageProvider>
#include <QQuickImageProvider>

/// Serves the bundled line icons in whatever colour is asked for: `image://icon/<name>/<rrggbb>`.
class IconProvider : public QQuickImageProvider {
public:
    IconProvider() : QQuickImageProvider(QQuickImageProvider::Image) {}
    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override;
};

/// Fetches avatars and cuts them into circles: `image://avatar/<percent-encoded URL>`.
/// `image://picture/<address, percent-encoded>`: a picture from a description or comment. Served from the
/// text's cache when already fetched, otherwise fetched over HTTPS with size and image limits.
class PictureProvider : public QQuickAsyncImageProvider {
public:
    QQuickImageResponse *requestImageResponse(const QString &id, const QSize &requestedSize) override;
};

class AvatarProvider : public QQuickAsyncImageProvider {
public:
    QQuickImageResponse *requestImageResponse(const QString &id, const QSize &requestedSize) override;
};
