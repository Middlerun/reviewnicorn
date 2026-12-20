#include "html.h"

#include <QRegularExpression>

QString Html::tidy(const QString &source, const QString &linkColor, const QString &codeBackground, const QString &quoteColor) {
    QString html = source;
    using RE = QRegularExpression;
    const auto options = RE::CaseInsensitiveOption | RE::DotMatchesEverythingOption;

    // Task lists: a disabled checkbox becomes a ballot-box character.
    static const RE checked(QStringLiteral("<input[^>]*type=\"checkbox\"[^>]*checked[^>]*>"), options);
    static const RE unchecked(QStringLiteral("<input[^>]*type=\"checkbox\"[^>]*>"), options);
    html.replace(checked, QStringLiteral("☑ "));
    html.replace(unchecked, QStringLiteral("☐ "));

    // Folded sections can't fold here, so they are shown open under their summary.
    static const RE summary(QStringLiteral("<summary[^>]*>(.*?)</summary>"), options);
    html.replace(summary, QStringLiteral("<p><b>▾ \\1</b></p>"));
    static const RE details(QStringLiteral("</?details[^>]*>"), options);
    html.replace(details, QString());

    static const RE table(QStringLiteral("<table[^>]*>"), options);
    html.replace(table, QStringLiteral("<table border=\"1\" cellspacing=\"0\" cellpadding=\"5\">"));
    static const RE quote(QStringLiteral("<blockquote[^>]*>"), options);
    html.replace(quote, QStringLiteral("<blockquote style=\"color:%1; margin-left:12px\">").arg(quoteColor));

    // Things rich text would show as stray text or broken boxes.
    static const RE dropped(QStringLiteral("<(script|style|svg|video|clipboard-copy)[^>]*>.*?</\\1>"), options);
    html.replace(dropped, QString());
    // Images wider than the text would run off the edge, so large ones are held to a readable width.
    static const RE wideImage(QStringLiteral("<img([^>]*?)\\swidth=\"(\\d{4,}|[7-9]\\d\\d)\"([^>]*)>"), options);
    html.replace(wideImage, QStringLiteral("<img\\1 width=\"640\"\\3>"));
    static const RE imageHeight(QStringLiteral("(<img[^>]*?)\\sheight=\"\\d+\""), options);
    html.replace(imageHeight, QStringLiteral("\\1"));

    const QString style = QStringLiteral(
        "<style>a { color: %1; text-decoration: none; } "
        "code, tt { font-family: monospace; background-color: %2; } "
        "pre { font-family: monospace; background-color: %2; white-space: pre-wrap; } "
        "h1 { font-size: x-large; } h2 { font-size: large; } h3, h4 { font-size: medium; }"
        "</style>").arg(linkColor, codeBackground);
    return style + html.trimmed();
}
