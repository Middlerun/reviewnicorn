#pragma once

#include <QList>
#include <QString>

/// Lightweight single-line syntax colouring: comments, strings, numbers and common keywords.
/// The only state carried between lines is whether a block comment is open.
namespace Highlighter {

enum class Token { Plain, Keyword, String, Number, Comment };

struct Span {
    int start = 0;
    int length = 0;
    Token token = Token::Plain;
};

/// The name the highlighter knows a file's language by: its extension, or its whole name if it has none.
QString language(const QString &path);

/// Whether a line leaves a block comment open for the next line.
bool endsInBlockComment(const QString &text, const QString &language, bool startingInside);

/// The line split into tokens, covering every character in order. Languages with nothing to colour,
/// and very long lines, come back as one plain span.
QList<Span> highlight(const QString &text, const QString &language, bool startingInside = false);

}
