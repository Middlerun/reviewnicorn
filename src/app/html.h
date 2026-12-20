#pragma once

#include <QSet>
#include <QString>

namespace Html {
/// Folds the `<details>` sections of GitHub's HTML. Each section's summary becomes a line linking to
/// `details:<n>`, counting sections from the top, and a closed section's contents are left out. A section
/// is open when it says so, unless its number is in `toggled`, which reverses that.
QString fold(const QString &html, const QSet<int> &toggled);
}
