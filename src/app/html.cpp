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
        out += QStringLiteral("<p><a href=\"details:%1\">%2 %3</a></p>").arg(index).arg(open ? QStringLiteral("▾") : QStringLiteral("▸"), title);
        if (!open) closedAt = depth;
    }
    if (!closedAt) out += QStringView(html).mid(from);
    return out;
}

QString Html::tidy(const QString &source, const QString &linkColor, const QString &codeBackground, const QString &quoteColor) {
    QString html = source;
    using RE = QRegularExpression;
    const auto options = RE::CaseInsensitiveOption | RE::DotMatchesEverythingOption;

    // Task lists: a disabled checkbox becomes a ballot-box character.
    static const RE checked(QStringLiteral("<input[^>]*type=\"checkbox\"[^>]*checked[^>]*>"), options);
    static const RE unchecked(QStringLiteral("<input[^>]*type=\"checkbox\"[^>]*>"), options);
    html.replace(checked, QStringLiteral("☑ "));
    html.replace(unchecked, QStringLiteral("☐ "));

    // A code block becomes a one-cell table, which is what gives it padding around the code. RichText
    // tells these from real tables by their having no border.
    static const RE block(QStringLiteral("<pre[^>]*>(.*?)</pre>"), options);
    static const RE codeTag(QStringLiteral("</?code[^>]*>"), options);
    QString out;
    qsizetype from = 0;
    for (auto it = block.globalMatch(html); it.hasNext();) {
        const auto match = it.next();
        QString code = match.captured(1);
        code.remove(codeTag);
        if (code.endsWith(u'\n')) code.chop(1);
        out += QStringView(html).mid(from, match.capturedStart() - from);
        out += QStringLiteral("<table border=\"0\" cellspacing=\"0\" cellpadding=\"12\" width=\"100%\"><tr><td><pre>%1</pre></td></tr></table>").arg(code);
        from = match.capturedEnd();
    }
    html = out + QStringView(html).mid(from);

    static const RE table(QStringLiteral("<table(?! border=\"0\")[^>]*>"), options);
    html.replace(table, QStringLiteral("<table border=\"1\" cellspacing=\"0\" cellpadding=\"6\">"));
    static const RE quote(QStringLiteral("<blockquote[^>]*>"), options);
    html.replace(quote, QStringLiteral("<blockquote style=\"color:%1; margin-left:12px\">").arg(quoteColor));

    // Things rich text would show as stray text or broken boxes.
    static const RE dropped(QStringLiteral("<(script|style|svg|video|clipboard-copy)[^>]*>.*?</\\1>"), options);
    html.replace(dropped, QString());
    // RichText sizes pictures itself, from their width and the room there is.
    static const RE imageHeight(QStringLiteral("(<img[^>]*?)\\sheight=\"\\d+\""), options);
    html.replace(imageHeight, QStringLiteral("\\1"));

    // Sizes follow GitHub's, which are relative to its 14px text: here the text is 13px.
    const QString style = QStringLiteral(
        "<style>a { color: %1; text-decoration: none; } "
        "code, tt { font-family: monospace; font-size: 12px; background-color: %2; } "
        "pre { font-family: monospace; font-size: 12px; white-space: pre-wrap; margin-top: 0; margin-bottom: 0; } "
        "p { margin-top: 0; margin-bottom: 12px; } "
        "h1 { font-size: 24px; margin-top: 20px; margin-bottom: 18px; } "
        "h2 { font-size: 19px; margin-top: 20px; margin-bottom: 18px; } "
        "h3 { font-size: 16px; margin-top: 20px; margin-bottom: 12px; } "
        "h4 { font-size: 13px; margin-top: 18px; margin-bottom: 12px; } "
        "h5, h6 { font-size: 12px; margin-top: 18px; margin-bottom: 12px; } "
        "ul, ol { margin-top: 0; margin-bottom: 12px; } li { margin-top: 3px; } "
        "table { margin-top: 0; margin-bottom: 0; }"
        "</style>").arg(linkColor, codeBackground);
    return style + html.trimmed();
}
