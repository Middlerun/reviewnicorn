#pragma once

#include <QSet>
#include <QString>

namespace Html {
/// Folds the `<details>` sections of GitHub's HTML. Each section's summary becomes a line linking to
/// `details:<n>`, counting sections from the top, and a closed section's contents are left out. A section
/// is open when it says so, unless its number is in `toggled`, which reverses that.
QString fold(const QString &html, const QSet<int> &toggled);

/// GitHub's rendered HTML, adjusted to what Qt's rich text can show:
/// task-list boxes become characters, tables get borders, and links take the given colour.
QString tidy(const QString &html, const QString &linkColor, const QString &codeBackground, const QString &quoteColor);
}
