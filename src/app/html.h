#pragma once

#include <QString>

namespace Html {
/// GitHub's rendered HTML, adjusted to what Qt's rich text can show: folded sections are laid open,
/// task-list boxes become characters, tables get borders, and links take the given colour.
QString tidy(const QString &html, const QString &linkColor, const QString &codeBackground, const QString &quoteColor);
}
