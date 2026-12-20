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
/// `image://picture/<address, percent-encoded>`: a picture from a description or comment, as the text
/// that shows it already fetched it. GitHub's addresses for pictures in private repositories stop working
/// after a few minutes, so asking for it again could fail.
class PictureProvider : public QQuickImageProvider {
public:
    PictureProvider() : QQuickImageProvider(Image) {}
    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override;
};

class AvatarProvider : public QQuickAsyncImageProvider {
public:
    QQuickImageResponse *requestImageResponse(const QString &id, const QSize &requestedSize) override;
};
