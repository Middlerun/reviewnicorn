#include "safeimage.h"

#include <QAbstractSocket>
#include <QBuffer>
#include <QHostAddress>
#include <QImageReader>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QStringList>

namespace {

QNetworkAccessManager &network() {
    static QNetworkAccessManager manager;
    return manager;
}

bool isPrivateV4(quint32 v4) {
    const int a = int(v4 >> 24), b = int((v4 >> 16) & 0xff);
    return a == 0 || a == 10 || a == 127
        || (a == 100 && b >= 64 && b <= 127)       // 100.64.0.0/10
        || (a == 169 && b == 254)                  // link-local / cloud metadata
        || (a == 172 && b >= 16 && b <= 31)        // 172.16.0.0/12
        || (a == 192 && b == 168)                  // 192.168.0.0/16
        || a >= 224;                               // multicast / reserved
}

bool isLocalHost(const QString &host) {
    QString h = host.toLower();
    while (h.endsWith(u'.')) h.chop(1);
    if (h.isEmpty() || h == QLatin1String("localhost") || h.endsWith(QLatin1String(".localhost"))
        || h.endsWith(QLatin1String(".local")) || h.endsWith(QLatin1String(".internal"))) {
        return true;
    }
    QHostAddress address;
    if (!address.setAddress(h)) return false;
    if (address.protocol() == QAbstractSocket::IPv4Protocol) return isPrivateV4(address.toIPv4Address());
    if (address.protocol() == QAbstractSocket::IPv6Protocol) {
        if (address.isLoopback() || address.isLinkLocal() || address.isMulticast()) return true;
        if (address.isInSubnet(QHostAddress(QStringLiteral("fc00::")), 7)) return true;
        if (address.isInSubnet(QHostAddress(QStringLiteral("::ffff:0:0")), 96)) return true;
        if (address.isInSubnet(QHostAddress(QStringLiteral("::")), 128)) return true;
        return false;
    }
    return false;
}

bool isGithubHost(const QString &host) {
    return host == QLatin1String("github.com") || host.endsWith(QLatin1String(".github.com"))
        || host == QLatin1String("githubusercontent.com") || host.endsWith(QLatin1String(".githubusercontent.com"))
        || host == QLatin1String("githubassets.com") || host.endsWith(QLatin1String(".githubassets.com"));
}

} // namespace

namespace SafeImage {

bool allowed(const QUrl &url, UrlPolicy policy) {
    if (!url.isValid() || url.scheme().compare(QLatin1String("https"), Qt::CaseInsensitive) != 0) return false;
    if (!url.userInfo().isEmpty()) return false;
    const QString host = url.host().toLower();
    if (host.isEmpty() || isLocalHost(host)) return false;
    if (policy == UrlPolicy::GithubHosts && !isGithubHost(host)) return false;
    return true;
}

Decoded decode(const QByteArray &data) {
    Decoded out;
    if (data.isEmpty() || data.size() > maxDownloadBytes) {
        out.error = QStringLiteral("Image is too large or empty.");
        return out;
    }
    QBuffer buffer;
    buffer.setData(data);
    if (!buffer.open(QIODevice::ReadOnly)) {
        out.error = QStringLiteral("Couldn't read the image.");
        return out;
    }
    QImageReader reader;
    reader.setDevice(&buffer);
    reader.setDecideFormatFromContent(true);
    reader.setAutoTransform(true);
    const QSize declared = reader.size();
    if (declared.isValid() && (declared.width() > maxDimension || declared.height() > maxDimension
                               || qint64(declared.width()) * declared.height() > maxPixels)) {
        out.error = QStringLiteral("Image dimensions are too large.");
        return out;
    }

    const QImage first = reader.read();
    if (first.isNull()) {
        out.error = reader.errorString().isEmpty() ? QStringLiteral("Not an image.") : reader.errorString();
        return out;
    }
    if (first.width() > maxDimension || first.height() > maxDimension || qint64(first.width()) * first.height() > maxPixels) {
        out.error = QStringLiteral("Image dimensions are too large.");
        return out;
    }
    out.frames.append(first);
    out.delays.append(qMax(20, reader.nextImageDelay()));
    qint64 totalBytes = first.sizeInBytes();
    while (reader.canRead() && out.frames.size() < maxFrames) {
        const QImage frame = reader.read();
        if (frame.isNull()) break;
        if (frame.width() > maxDimension || frame.height() > maxDimension
            || qint64(frame.width()) * frame.height() > maxPixels) {
            out = Decoded{};
            out.error = QStringLiteral("Image dimensions are too large.");
            return out;
        }
        totalBytes += frame.sizeInBytes();
        if (totalBytes > maxDecodedBytes) {
            out = Decoded{};
            out.error = QStringLiteral("Animated image is too large.");
            return out;
        }
        out.frames.append(frame);
        out.delays.append(qMax(20, reader.nextImageDelay()));
    }
    out.image = first;
    return out;
}

Fetcher::Fetcher(QUrl url, UrlPolicy policy, Callback done, QObject *parent)
    : QObject(parent), url(std::move(url)), policy(policy), done(std::move(done)) {}

Fetcher::~Fetcher() { abort(); }

void Fetcher::start() {
    if (aborted) return;
    const QUrl target = url;
    if (!SafeImage::allowed(target, policy)) {
        fail(QStringLiteral("This address isn't allowed."));
        return;
    }
    fetch(target, 0);
}

void Fetcher::abort() {
    aborted = true;
    done = {};
    if (reply) {
        QNetworkReply *r = reply;
        reply = nullptr;
        QObject::disconnect(r, nullptr, this, nullptr);
        r->abort();
        r->deleteLater();
    }
}

void Fetcher::fetch(const QUrl &current, int redirects) {
    if (aborted || finished) return;
    QNetworkRequest request(current);
    request.setRawHeader("User-Agent", "Reviewnicorn");
    request.setTransferTimeout(30'000);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    QNetworkReply *r = network().get(request);
    reply = r;
    QObject::connect(r, &QNetworkReply::downloadProgress, this, [r](qint64 received, qint64 total) {
        if (total > maxDownloadBytes || received > maxDownloadBytes) r->abort();
    });
    QObject::connect(r, &QNetworkReply::finished, this, [this, r, current, redirects] {
        if (reply != r) return;
        reply = nullptr;
        r->deleteLater();
        if (aborted || finished) return;

        const QUrl redirect = r->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl();
        if (r->error() == QNetworkReply::NoError && redirect.isValid()) {
            const QUrl next = current.resolved(redirect);
            if (redirects >= maxRedirects || !SafeImage::allowed(next, policy)) {
                fail(QStringLiteral("The image redirected to a disallowed address."));
                return;
            }
            fetch(next, redirects + 1);
            return;
        }
        if (r->error() != QNetworkReply::NoError) {
            fail(QStringLiteral("Couldn't load the image: %1").arg(r->errorString()));
            return;
        }
        const QByteArray data = r->readAll();
        if (data.size() > maxDownloadBytes) {
            fail(QStringLiteral("Image is too large."));
            return;
        }
        const Decoded decoded = SafeImage::decode(data);
        if (decoded.isNull()) {
            fail(decoded.error.isEmpty() ? QStringLiteral("Not an image.") : decoded.error);
            return;
        }
        complete(decoded);
    });
}

void Fetcher::complete(const Decoded &decoded) {
    if (finished) return;
    finished = true;
    Callback callback = std::move(done);
    done = {};
    deleteLater();
    if (!aborted && callback) callback(decoded);
}

void Fetcher::fail(const QString &message) {
    Decoded decoded;
    decoded.error = message;
    complete(decoded);
}

} // namespace SafeImage
