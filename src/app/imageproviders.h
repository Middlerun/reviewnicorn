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
class AvatarProvider : public QQuickAsyncImageProvider {
public:
    QQuickImageResponse *requestImageResponse(const QString &id, const QSize &requestedSize) override;
};
