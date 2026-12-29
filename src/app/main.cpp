#include "appmodel.h"
#include "asksession.h"
#include "diffview.h"
#include "html.h"
#include "md4c-html.h"
#include "imageproviders.h"
#include "listmodel.h"
#include "prefs.h"
#include "richtext.h"
#include "prstore.h"
#include "theme.h"

#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QElapsedTimer>
#include <QFileSystemWatcher>
#include <QFont>
#include <QGuiApplication>
#include <QIcon>
#include <QProcessEnvironment>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QSettings>
#include <QTimer>

/// Small things QML needs that it can't do itself.
class Helpers : public QObject {
    Q_OBJECT

public:
    using QObject::QObject;

    Q_INVOKABLE QString relativeTime(double milliseconds) const {
        return ::relativeTime(QDateTime::fromMSecsSinceEpoch(qint64(milliseconds), QTimeZone::UTC));
    }
    /// Markdown as HTML, for an HtmlText: Claude's answers. Raw HTML in it is shown as text, not obeyed.
    Q_INVOKABLE QString markdownHtml(const QString &markdown) const {
        const QByteArray source = markdown.toUtf8();
        QByteArray html;
        md_html(source.constData(), MD_SIZE(source.size()),
                [](const MD_CHAR *text, MD_SIZE size, void *out) { static_cast<QByteArray *>(out)->append(text, size); },
                &html, MD_DIALECT_GITHUB | MD_FLAG_NOHTML, 0);
        return QString::fromUtf8(html);
    }
    Q_INVOKABLE void copy(const QString &text) const { QGuiApplication::clipboard()->setText(text); }
    /// Opens only ordinary web and mail links. Content in pull requests can contain any URL scheme, and
    /// handing file: or custom schemes to the OS can launch local handlers or open local files.
    Q_INVOKABLE bool openUrl(const QString &url) const {
        const QUrl address(url);
        if (!address.isValid()) return false;
        const QString scheme = address.scheme().toLower();
        if (scheme == QLatin1String("mailto")) return !address.path().isEmpty() && QDesktopServices::openUrl(address);
        if (scheme != QLatin1String("https") && scheme != QLatin1String("http")) return false;
        if (address.host().isEmpty() || !address.userInfo().isEmpty()) return false;
        return QDesktopServices::openUrl(address);
    }
    Q_INVOKABLE bool debugFlag(const QString &name) const { return qEnvironmentVariableIsSet(("REVIEWNICORN_DEBUG_" + name).toLatin1()); }
    Q_INVOKABLE QString categoryLabel(const QString &name) const {
        const auto category = Category::fromName(name);
        return category ? Category::label(*category) : QString();
    }
    Q_INVOKABLE QString categoryHelp(const QString &name) const {
        const auto category = Category::fromName(name);
        return category ? Category::help(*category) : QString();
    }
    /// GitHub's reactions in the order it shows them: `{content, emoji}`.
    Q_INVOKABLE QVariantList reactionChoices() const;
};

#include "github.h"

QVariantList Helpers::reactionChoices() const {
    QVariantList list;
    for (const auto &[content, emoji] : GitHub::reactionEmoji()) list.append(QVariantMap{{"content", content}, {"emoji", emoji}});
    return list;
}

/// Dev aid: with REVIEWNICORN_SNAPSHOT=<path.png> set, the app writes an image of its own window to that
/// path every few seconds, so the interface can be checked without anyone looking at the screen.
static void startDebugSnapshots(QQuickWindow *window) {
    const QString path = qEnvironmentVariable("REVIEWNICORN_SNAPSHOT");
    if (path.isEmpty()) return;
    auto *timer = new QTimer(window);
    QObject::connect(timer, &QTimer::timeout, window, [window, path] {
        if (!window->grabWindow().save(path)) qWarning("snapshot: couldn't write %s", qPrintable(path));
    });
    timer->start(3000);
}

/// Dev aid: with REVIEWNICORN_DEBUG_SCROLL=<seconds> set, the app waits that long, then scrolls its tallest
/// scrolling area up and down by itself and writes the time between frames to stderr twice a second.
/// Used with REVIEWNICORN_DEBUG_EXPAND to measure diff scrolling.
static void startDebugScroll(QQuickWindow *window) {
    if (!qEnvironmentVariableIsSet("REVIEWNICORN_DEBUG_SCROLL")) return;
    const double delay = qMax(1.0, qEnvironmentVariable("REVIEWNICORN_DEBUG_SCROLL").section(u',', 0, 0).toDouble());
    QTimer::singleShot(int(delay * 1000), window, [window] {
        QQuickItem *tallest = nullptr;
        std::function<void(QQuickItem *)> visit = [&](QQuickItem *item) {
            if (item->inherits("QQuickFlickable") && item->isVisible()
                && (!tallest || item->property("contentHeight").toDouble() > tallest->property("contentHeight").toDouble())) {
                tallest = item;
            }
            for (QQuickItem *child : item->childItems()) visit(child);
        };
        visit(window->contentItem());
        if (!tallest) {
            qWarning("scroll: no scrolling area");
            return;
        }
        qWarning("scroll: content is %d pixels tall", int(tallest->property("contentHeight").toDouble()));
        struct State {
            double y = 0, step = 40, worst = 0;
            int frames = 0;
            QElapsedTimer sinceFrame, sinceReport;
        };
        auto state = std::make_shared<State>();
        state->sinceFrame.start();
        state->sinceReport.start();
        // One step for every frame the window actually shows.
        QObject::connect(window, &QQuickWindow::frameSwapped, tallest, [tallest, state] {
            const double elapsed = state->sinceFrame.nsecsElapsed() / 1e6;
            state->sinceFrame.restart();
            state->worst = qMax(state->worst, elapsed);
            state->frames++;
            if (state->sinceReport.elapsed() >= 500) {
                qWarning("scroll: %.1f ms a frame, worst %.1f ms", state->sinceReport.elapsed() / double(state->frames), state->worst);
                state->frames = 0;
                state->worst = 0;
                state->sinceReport.restart();
            }
            const double limit = tallest->property("contentHeight").toDouble() - tallest->height();
            state->y += state->step;
            if (state->y > limit || state->y < 0) {
                state->step = -state->step;
                state->y += state->step;
            }
            tallest->setProperty("contentY", state->y);
        });
        tallest->setProperty("contentY", 1.0);
    });
}

#ifndef REVIEWNICORN_DEV_AIDS
/// Release builds ignore REVIEWNICORN_* overrides: they can load arbitrary QML, write screenshots to
/// arbitrary paths, or redirect settings and cached data.
static void stripDevelopmentEnvironment() {
    const QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    for (const QString &key : env.keys()) {
        if (key.startsWith(QLatin1String("REVIEWNICORN_"))) qunsetenv(key.toLocal8Bit().constData());
    }
}
#endif

int main(int argc, char *argv[]) {
#ifndef REVIEWNICORN_DEV_AIDS
    stripDevelopmentEnvironment();
#endif
    QCoreApplication::setOrganizationName(QStringLiteral("Reviewnicorn"));
    QCoreApplication::setApplicationName(QStringLiteral("Reviewnicorn"));
    // Dev aid: REVIEWNICORN_SETTINGS_DIR keeps settings in a file in that folder, apart from the real ones.
    if (const QString folder = qEnvironmentVariable("REVIEWNICORN_SETTINGS_DIR"); !folder.isEmpty()) {
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, folder);
    }
    QGuiApplication app(argc, argv);
    QGuiApplication::setApplicationDisplayName(QStringLiteral("Reviewnicorn"));
    QGuiApplication::setDesktopFileName(QStringLiteral("reviewnicorn"));
    QGuiApplication::setWindowIcon(QIcon(QStringLiteral(":/qt/qml/Reviewnicorn/resources/AppIcon.png")));

    // The controls are restyled by the app, which needs a style that allows it; the native ones don't.
    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE")) QQuickStyle::setStyle(QStringLiteral("Basic"));
    QFont font = app.font();
    font.setPixelSize(Theme::shared().fontSize());
    app.setFont(font);

    AppModel model;
    Helpers helpers;
    const char *uri = "Reviewnicorn.Core";
    qmlRegisterSingletonInstance(uri, 1, 0, "App", &model);
    qmlRegisterSingletonInstance(uri, 1, 0, "Prefs", &Prefs::shared());
    qmlRegisterSingletonInstance(uri, 1, 0, "Theme", &Theme::shared());
    qmlRegisterSingletonInstance(uri, 1, 0, "Helpers", &helpers);
    qmlRegisterType<DiffView>(uri, 1, 0, "DiffView");
    qmlRegisterType<RichText>(uri, 1, 0, "RichText");
    qmlRegisterUncreatableType<PRStore>(uri, 1, 0, "PRStore", QStringLiteral("Stores belong to the app model"));
    qmlRegisterUncreatableType<AskSession>(uri, 1, 0, "AskSession", QStringLiteral("Sessions belong to a store"));
    qmlRegisterUncreatableType<VariantListModel>(uri, 1, 0, "VariantListModel", QStringLiteral("Models belong to their owners"));

    QQmlApplicationEngine engine;
    engine.addImageProvider(QStringLiteral("icon"), new IconProvider);
    engine.addImageProvider(QStringLiteral("avatar"), new AvatarProvider);
    engine.addImageProvider(QStringLiteral("picture"), new PictureProvider);

    // Dev aid: with REVIEWNICORN_QML_DIR=<the qml folder> the interface is read from those files, not from the
    // copies built into the program, and is loaded again whenever one of them is saved. The app's state lives
    // in C++, so the same pull request is still open afterwards. A file that fails to load leaves no window;
    // the error is in the terminal, and the next save tries again.
    const QString qmlFolder = qEnvironmentVariable("REVIEWNICORN_QML_DIR");
    auto load = [&] {
        if (qmlFolder.isEmpty()) {
            engine.loadFromModule("Reviewnicorn", "Main");
        } else {
            engine.load(QUrl::fromLocalFile(QDir(qmlFolder).absoluteFilePath(QStringLiteral("Main.qml"))));
        }
        if (engine.rootObjects().isEmpty()) return;
        if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first())) {
            startDebugSnapshots(window);
            startDebugScroll(window);
        }
    };
    if (qmlFolder.isEmpty()) {
        QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app, [] { QCoreApplication::exit(1); }, Qt::QueuedConnection);
    }
    load();
    if (qmlFolder.isEmpty() && engine.rootObjects().isEmpty()) return 1;

    QFileSystemWatcher watcher;
    QTimer reload;
    if (!qmlFolder.isEmpty()) {
        // Editors save by replacing the file, which ends the watch on it, so the watches are renewed each time.
        auto watch = [&] {
            QStringList paths{qmlFolder};
            for (const QString &name : QDir(qmlFolder).entryList({QStringLiteral("*.qml"), QStringLiteral("*.js")}, QDir::Files)) {
                paths.append(QDir(qmlFolder).absoluteFilePath(name));
            }
            watcher.addPaths(paths);
        };
        watch();
        // One save can touch a file several times; wait for it to settle.
        reload.setSingleShot(true);
        reload.setInterval(150);
        QObject::connect(&watcher, &QFileSystemWatcher::fileChanged, &reload, qOverload<>(&QTimer::start));
        QObject::connect(&watcher, &QFileSystemWatcher::directoryChanged, &reload, qOverload<>(&QTimer::start));
        QObject::connect(&reload, &QTimer::timeout, &app, [&] {
            QRect geometry;
            const QList<QObject *> roots = engine.rootObjects();
            for (QObject *root : roots) {
                if (auto *window = qobject_cast<QQuickWindow *>(root)) geometry = window->geometry();
                delete root;
            }
            engine.clearComponentCache();
            load();
            if (!engine.rootObjects().isEmpty() && geometry.isValid()) {
                if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first())) window->setGeometry(geometry);
            }
            watch();
            qInfo("Reloaded the interface from %s", qPrintable(qmlFolder));
        });
    }
    return app.exec();
}

#include "main.moc"
