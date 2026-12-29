#pragma once

#include <QImage>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QUrl>

#include <functional>

class QNetworkReply;

/// Policy and bounded decoding for images that come from pull request content.
namespace SafeImage {

enum class UrlPolicy {
    /// HTTPS on a public host (not loopback, link-local or private).
    PublicHttps,
    /// HTTPS on a GitHub-owned host, for images that are fetched automatically.
    GithubHosts,
};

inline constexpr qint64 maxDownloadBytes = 16 * 1024 * 1024;
inline constexpr qint64 maxPixels = 20'000'000;
inline constexpr int maxDimension = 8192;
inline constexpr int maxFrames = 200;
inline constexpr qint64 maxDecodedBytes = 128 * 1024 * 1024;
inline constexpr int maxRedirects = 4;

bool allowed(const QUrl &url, UrlPolicy policy);

struct Decoded {
    QImage image;
    QList<QImage> frames;
    QList<int> delays;
    QString error;

    bool isNull() const { return image.isNull(); }
};

/// Decodes image bytes with pixel, dimension and frame limits.
Decoded decode(const QByteArray &data);

/// Downloads one image, checking every redirect hop against the policy and bounding the response size.
/// Lives on the GUI thread. The callback runs once on that thread unless the fetcher was aborted.
class Fetcher : public QObject {
public:
    using Callback = std::function<void(const Decoded &)>;

    Fetcher(QUrl url, UrlPolicy policy, Callback done, QObject *parent = nullptr);
    ~Fetcher() override;

    void start();
    /// Stops the request and clears the callback, safe to call from a destructor.
    void abort();

private:
    void fetch(const QUrl &current, int redirects);
    void complete(const Decoded &decoded);
    void fail(const QString &message);

    QUrl url;
    UrlPolicy policy;
    Callback done;
    QPointer<QNetworkReply> reply;
    bool aborted = false;
    bool finished = false;
};

} // namespace SafeImage
