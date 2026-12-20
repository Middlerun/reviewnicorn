#pragma once

#include <QHash>
#include <QList>
#include <QRegularExpression>
#include <QSet>
#include <QString>
#include <QStringList>

#include <optional>

/// A parsed CODEOWNERS file. As on GitHub, the last matching rule decides a file's owners.
class CodeOwners {
    struct Rule {
        QRegularExpression regex;
        QStringList owners;
        /// A fallback such as `*` that matches every file in the repository.
        bool isCatchAll = false;
    };
    QList<Rule> rules;

    const Rule *rule(const QString &path) const;

public:
    CodeOwners() = default;
    explicit CodeOwners(const QString &text);

    /// Owners of a path (`@user`, `@org/team` or an email), or none if no rule matches
    /// or the last matching rule names nobody.
    QStringList owners(const QString &path) const;

    /// Owners named by a rule for this path specifically. Empty when the only match is a catch-all
    /// fallback, which says who reviews by default and not who owns the file.
    QStringList specificOwners(const QString &path) const;

    /// Owners (lower-cased) of files that no owner has approved yet. A file counts as approved once any
    /// one of its owners approves: a named person, or a member of a named team.
    /// `teamMembers` maps `org/team-slug` to member logins, all lower-cased.
    QSet<QString> outstandingOwners(const QStringList &paths, const QSet<QString> &approvers,
                                    const QHash<QString, QSet<QString>> &teamMembers) const;

    /// Translates a CODEOWNERS pattern (gitignore-style) into a regular expression over repo-relative paths.
    static std::optional<QRegularExpression> regex(const QString &pattern);
};
