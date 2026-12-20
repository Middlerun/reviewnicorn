#include "highlighter.h"

#include <QSet>

#include <functional>

namespace {

const QSet<QString> &keywords() {
    static const QSet<QString> set = {
        "let", "var", "const", "func", "function", "fn", "def", "return", "if", "else", "elif", "for", "while",
        "do", "switch", "case", "default", "break", "continue", "import", "from", "export", "package", "use", "mod",
        "class", "struct", "enum", "interface", "type", "protocol", "extension", "trait", "impl", "extends", "implements",
        "public", "private", "protected", "internal", "static", "final", "abstract", "override", "readonly", "pub",
        "async", "await", "try", "catch", "finally", "throw", "throws", "raise", "except", "guard", "defer",
        "new", "delete", "in", "of", "as", "is", "where", "match", "with", "yield", "lambda", "pass",
        "self", "this", "super", "nil", "null", "undefined", "None", "true", "false", "True", "False",
        "void", "typeof", "instanceof", "namespace", "module", "declare", "select", "insert", "update", "create",
        "table", "alter", "drop", "SELECT", "FROM", "WHERE", "INSERT", "UPDATE", "DELETE", "CREATE", "TABLE",
        "ALTER", "DROP", "JOIN", "AND", "OR", "NOT", "NULL", "and", "or", "not", "end", "then", "begin",
    };
    return set;
}

const QSet<QString> &hashCommentExts() {
    static const QSet<QString> set = {
        "py", "rb", "sh", "bash", "zsh", "yml", "yaml", "toml", "tf", "graphql", "gql", "pl", "r", "dockerfile",
        "makefile", "conf", "ini", "env", "gitignore", "ex", "exs", "cmake",
    };
    return set;
}

const QSet<QString> &dashCommentExts() {
    static const QSet<QString> set = {"sql", "lua", "hs", "elm"};
    return set;
}

const QSet<QString> &plainExts() {
    static const QSet<QString> set = {"md", "mdx", "txt", "csv", "lock", "svg", "snap", "log", ""};
    return set;
}

struct Block {
    QString open;
    QString close;
};

/// Block comment delimiters for a language, if it has them.
const Block *blockDelimiters(const QString &language) {
    static const Block markup{QStringLiteral("<!--"), QStringLiteral("-->")};
    static const Block slashStar{QStringLiteral("/*"), QStringLiteral("*/")};
    static const QSet<QString> markupLanguages = {"html", "xml", "vue", "svelte"};
    static const QSet<QString> none = {"lua", "hs", "elm", "json"};
    if (markupLanguages.contains(language)) return &markup;
    if (hashCommentExts().contains(language) || none.contains(language)) return nullptr;
    return &slashStar;
}

using Report = std::function<void(int start, int end, Highlighter::Token)>;

/// Splits a line into tokens, calling `report` for each in order, and returns whether the line ends
/// inside a block comment. Inside comments nothing else is recognised, so apostrophes and words
/// like "for" or "as" stay comment-coloured.
bool tokenize(const QString &chars, const QString &language, bool startingInside, const Report &report) {
    using Highlighter::Token;
    static const QSet<QString> noSlashComments = {"css", "html", "json", "xml"};
    const Block *block = blockDelimiters(language);
    const bool hashComments = hashCommentExts().contains(language);
    const bool dashComments = dashCommentExts().contains(language);
    const bool slashComments = !hashComments && !dashComments && !noSlashComments.contains(language);
    const int count = chars.size();

    auto matches = [&](const QString &pattern, int index) {
        return index + pattern.size() <= count && QStringView(chars).mid(index, pattern.size()) == pattern;
    };

    int i = 0;
    int plainStart = 0;
    auto flushPlain = [&](int end) {
        if (end > plainStart) report(plainStart, end, Token::Plain);
    };

    bool inside = startingInside;
    if (!inside && block && block->open == QLatin1String("/*")) {
        // A doc-comment continuation line ("  * text" or "  */") whose opening line is outside the hunk.
        int first = 0;
        while (first < count && (chars[first] == u' ' || chars[first] == u'\t')) first++;
        if (first < count && chars[first] == u'*'
            && (first + 1 >= count || chars[first + 1] == u' ' || chars[first + 1] == u'/')) {
            inside = true;
        }
    }

    while (i < count) {
        if (inside && block) {
            // Consume through the end of the block comment, or the rest of the line.
            int j = i;
            while (j < count && !matches(block->close, j)) j++;
            const int end = qMin(j + int(block->close.size()), count);
            report(i, end, Token::Comment);
            inside = j >= count;
            i = end;
            plainStart = i;
            continue;
        }

        const QChar c = chars[i];
        const QChar next = i + 1 < count ? chars[i + 1] : QChar();
        const QChar prev = i > 0 ? chars[i - 1] : QChar();

        if (block && matches(block->open, i)) {
            flushPlain(i);
            // Step past the opener so "/*/" isn't read as open-and-close.
            int j = i + block->open.size();
            while (j < count && !matches(block->close, j)) j++;
            const int end = qMin(j + int(block->close.size()), count);
            report(i, end, Token::Comment);
            inside = j >= count;
            i = end;
            plainStart = i;
            continue;
        }
        const bool startsLineComment = (slashComments && c == u'/' && next == u'/' && prev != u':')
            || (hashComments && c == u'#' && (i == 0 || prev == u' ' || prev == u'\t'))
            || (dashComments && c == u'-' && next == u'-');
        if (startsLineComment) {
            flushPlain(i);
            report(i, count, Token::Comment);
            return false;
        }
        if (c == u'"' || c == u'\'' || c == u'`') {
            flushPlain(i);
            int j = i + 1;
            while (j < count && chars[j] != c) j += chars[j] == u'\\' ? 2 : 1;
            const int end = qMin(j + 1, count);
            report(i, end, Token::String);
            i = end;
            plainStart = i;
            continue;
        }
        if (c.isLetter() || c == u'_' || c == u'$') {
            int j = i;
            while (j < count && (chars[j].isLetterOrNumber() || chars[j] == u'_' || chars[j] == u'$')) j++;
            if (keywords().contains(chars.mid(i, j - i))) {
                flushPlain(i);
                report(i, j, Token::Keyword);
                plainStart = j;
            }
            i = j;
            continue;
        }
        if (c.isNumber()) {
            flushPlain(i);
            int j = i;
            while (j < count && (chars[j].isLetterOrNumber() || chars[j] == u'.' || chars[j] == u'_')) j++;
            report(i, j, Token::Number);
            i = j;
            plainStart = i;
            continue;
        }
        i++;
    }
    flushPlain(count);
    return inside;
}

} // namespace

QString Highlighter::language(const QString &path) {
    const QString name = path.section(u'/', -1).toLower();
    const int dot = name.lastIndexOf(u'.');
    // A leading dot starts a hidden file's name, not an extension.
    return dot > 0 ? name.mid(dot + 1) : name;
}

bool Highlighter::endsInBlockComment(const QString &text, const QString &language, bool startingInside) {
    if (plainExts().contains(language) || text.size() >= 1000) return startingInside;
    return tokenize(text, language, startingInside, [](int, int, Token) {});
}

QList<Highlighter::Span> Highlighter::highlight(const QString &text, const QString &language, bool startingInside) {
    QList<Span> spans;
    if (plainExts().contains(language) || text.size() >= 1000) {
        if (!text.isEmpty()) spans.append({0, int(text.size()), Token::Plain});
        return spans;
    }
    tokenize(text, language, startingInside, [&](int start, int end, Token token) {
        spans.append({start, end - start, token});
    });
    return spans;
}
