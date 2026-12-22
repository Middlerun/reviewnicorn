#include "html.h"

#include <QHash>
#include <QRegularExpression>

namespace {

/// GitHub puts the alert's icon inside the title as an inline SVG octicon, which litehtml can't draw.
/// Replace it with an image this app's RichText serves from the bundled line icons.
QString withAlertIcons(const QString &html) {
    using RE = QRegularExpression;
    const auto options = RE::CaseInsensitiveOption | RE::DotMatchesEverythingOption;
    // GitHub wraps diagrams in a section that fills itself in with JavaScript, leaving the source code
    // in a pre element. There is no JavaScript here, so show just the source without the loading spinner.
    static const RE mermaid(QStringLiteral("<section\\b[^>]*data-type=\"mermaid\"[^>]*>.*?(<pre\\b[^>]*>.*?</pre>).*?</section>"), options);
    QString source = html;
    source.replace(mermaid, QStringLiteral("\\1"));

    static const RE svg(QStringLiteral("<svg\\b[^>]*class=\"[^\"]*octicon-([a-z0-9-]+)[^\"]*\"[^>]*>.*?</svg>"), options);
    static const QHash<QString, QString> icons{
        {"light-bulb", "lightbulb"}, {"info", "info"}, {"alert", "triangle-alert"},
        {"report", "circle-alert"}, {"stop", "octagon-x"},
    };
    QString out;
    qsizetype from = 0;
    for (auto it = svg.globalMatch(source); it.hasNext();) {
        const auto match = it.next();
        const QString icon = icons.value(match.captured(1).toLower());
        if (icon.isEmpty()) continue;
        out += QStringView(source).mid(from, match.capturedStart() - from);
        out += QStringLiteral("<img class=\"octicon mr-2\" src=\"alert:%1\" width=\"16\" height=\"16\" alt=\"\">").arg(icon);
        from = match.capturedEnd();
    }
    if (from == 0) return source;
    out += QStringView(source).mid(from);
    return out;
}

} // namespace

QString Html::fold(const QString &html, const QSet<int> &toggled) {
    using RE = QRegularExpression;
    const auto options = RE::CaseInsensitiveOption | RE::DotMatchesEverythingOption;
    static const RE tag(QStringLiteral("<details([^>]*)>|</details\\s*>"), options);
    static const RE summary(QStringLiteral("\\G\\s*<summary[^>]*>(.*?)</summary>"), options);
    static const RE openAttribute(QStringLiteral("\\bopen\\b"), RE::CaseInsensitiveOption);
    const QString source = withAlertIcons(html);
    QString out;
    qsizetype from = 0;
    int count = 0;
    // How many sections deep the text is, and how deep the closed section being left out started (0: none).
    int depth = 0, closedAt = 0;
    for (auto it = tag.globalMatch(source); it.hasNext();) {
        const auto match = it.next();
        if (match.capturedStart() < from) continue;
        if (!closedAt) out += QStringView(source).mid(from, match.capturedStart() - from);
        from = match.capturedEnd();
        if (match.captured().startsWith(QLatin1String("</"))) {
            if (depth == closedAt) closedAt = 0;
            depth = qMax(0, depth - 1);
            continue;
        }
        const int index = count++;
        ++depth;
        if (closedAt) continue;
        QString title = QStringLiteral("Details");
        if (const auto found = summary.match(source, from); found.hasMatch()) {
            title = found.captured(1).trimmed();
            from = found.capturedEnd();
        }
        const bool open = match.captured(1).contains(openAttribute) != toggled.contains(index);
        out += QStringLiteral("<p><a class=\"fold\" href=\"details:%1\">%2 %3</a></p>").arg(index).arg(open ? QStringLiteral("▾") : QStringLiteral("▸"), title);
        if (!open) closedAt = depth;
    }
    if (!closedAt) out += QStringView(source).mid(from);
    return out;
}
