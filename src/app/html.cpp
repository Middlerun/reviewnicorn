#include "html.h"

#include <QRegularExpression>

QString Html::fold(const QString &html, const QSet<int> &toggled) {
    using RE = QRegularExpression;
    const auto options = RE::CaseInsensitiveOption | RE::DotMatchesEverythingOption;
    static const RE tag(QStringLiteral("<details([^>]*)>|</details\\s*>"), options);
    static const RE summary(QStringLiteral("\\G\\s*<summary[^>]*>(.*?)</summary>"), options);
    static const RE openAttribute(QStringLiteral("\\bopen\\b"), RE::CaseInsensitiveOption);
    QString out;
    qsizetype from = 0;
    int count = 0;
    // How many sections deep the text is, and how deep the closed section being left out started (0: none).
    int depth = 0, closedAt = 0;
    for (auto it = tag.globalMatch(html); it.hasNext();) {
        const auto match = it.next();
        if (match.capturedStart() < from) continue;
        if (!closedAt) out += QStringView(html).mid(from, match.capturedStart() - from);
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
        if (const auto found = summary.match(html, from); found.hasMatch()) {
            title = found.captured(1).trimmed();
            from = found.capturedEnd();
        }
        const bool open = match.captured(1).contains(openAttribute) != toggled.contains(index);
        out += QStringLiteral("<p><a class=\"fold\" href=\"details:%1\">%2 %3</a></p>").arg(index).arg(open ? QStringLiteral("▾") : QStringLiteral("▸"), title);
        if (!open) closedAt = depth;
    }
    if (!closedAt) out += QStringView(html).mid(from);
    return out;
}
