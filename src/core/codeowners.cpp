#include "codeowners.h"

CodeOwners::CodeOwners(const QString &text) {
    static const QRegularExpression newline(QStringLiteral("[\r\n]+"));
    static const QRegularExpression whitespace(QStringLiteral("\\s+"));
    static const QStringList catchAlls = {"*", "**", "/**", "**/*"};
    for (const QString &rawLine : text.split(newline, Qt::SkipEmptyParts)) {
        // Drop comments; "\#" is an escaped literal hash, which is rare enough to ignore here.
        const QString line = rawLine.section(u'#', 0, 0);
        const QStringList parts = line.split(whitespace, Qt::SkipEmptyParts);
        if (parts.isEmpty()) continue;
        const auto pattern = regex(parts.first());
        if (!pattern) continue;
        rules.append(Rule{*pattern, parts.mid(1), catchAlls.contains(parts.first())});
    }
}

const CodeOwners::Rule *CodeOwners::rule(const QString &path) const {
    for (auto it = rules.crbegin(); it != rules.crend(); ++it) {
        if (it->regex.match(path).hasMatch()) return &*it;
    }
    return nullptr;
}

QStringList CodeOwners::owners(const QString &path) const {
    const Rule *match = rule(path);
    return match ? match->owners : QStringList();
}

QStringList CodeOwners::specificOwners(const QString &path) const {
    const Rule *match = rule(path);
    return match && !match->isCatchAll ? match->owners : QStringList();
}

QSet<QString> CodeOwners::outstandingOwners(const QStringList &paths, const QSet<QString> &approvers,
                                            const QHash<QString, QSet<QString>> &teamMembers) const {
    QSet<QString> outstanding;
    for (const QString &path : paths) {
        QStringList lowered;
        bool approved = false;
        for (const QString &owner : owners(path)) {
            const QString lower = owner.toLower();
            lowered.append(lower);
            const QString name = lower.mid(1);
            if (approvers.contains(name) || teamMembers.value(name).intersects(approvers)) approved = true;
        }
        if (!approved) outstanding.unite(QSet<QString>(lowered.cbegin(), lowered.cend()));
    }
    return outstanding;
}

std::optional<QRegularExpression> CodeOwners::regex(const QString &pattern) {
    QString body = pattern;
    const bool directoryOnly = body.endsWith(u'/');
    if (directoryOnly) body.chop(1);
    // A slash anywhere but the end ties the pattern to the repository root.
    const bool anchored = body.contains(u'/');
    if (body.startsWith(u'/')) body.remove(0, 1);
    if (body.isEmpty()) return std::nullopt;
    // "docs/*" covers files directly in docs, not in its subdirectories.
    const bool directChildrenOnly = body.endsWith(QLatin1String("/*"));

    QString out;
    int i = 0;
    while (i < body.size()) {
        const QChar c = body[i];
        if (c == u'*' && i + 1 < body.size() && body[i + 1] == u'*') {
            if (i + 2 < body.size() && body[i + 2] == u'/') {
                out += QLatin1String("(?:.*/)?"); // "**/" spans any number of directories, including none
                i += 3;
            } else {
                out += QLatin1String(".*");
                i += 2;
            }
        } else if (c == u'*') {
            out += QLatin1String("[^/]*");
            i += 1;
        } else if (c == u'?') {
            out += QLatin1String("[^/]");
            i += 1;
        } else {
            out += QRegularExpression::escape(QString(c));
            i += 1;
        }
    }

    const QLatin1String prefix(anchored ? "^" : "^(?:.*/)?");
    // A pattern that names a directory also covers everything inside it.
    const QLatin1String suffix(directoryOnly ? "/.*$" : directChildrenOnly ? "$" : "(?:/.*)?$");
    QRegularExpression result(prefix + out + suffix);
    if (!result.isValid()) return std::nullopt;
    return result;
}
