#pragma once

#include <QColor>
#include <QFont>
#include <QObject>

/// The app's colours and fonts, in a light and a dark set. Which one is chosen in Settings, where
/// the default follows the system. REVIEWNICORN_THEME=light or dark picks one regardless of both.
class Theme : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool dark MEMBER dark NOTIFY changed)
    Q_PROPERTY(QString monoFamily READ monoFamily CONSTANT)
    Q_PROPERTY(int monoSize READ monoSize CONSTANT)
    Q_PROPERTY(int fontSize READ fontSize CONSTANT)
    Q_PROPERTY(QColor window MEMBER window NOTIFY changed)
    Q_PROPERTY(QColor canvas MEMBER canvas NOTIFY changed)
    Q_PROPERTY(QColor panel MEMBER panel NOTIFY changed)
    Q_PROPERTY(QColor card MEMBER card NOTIFY changed)
    Q_PROPERTY(QColor border MEMBER border NOTIFY changed)
    Q_PROPERTY(QColor text MEMBER text NOTIFY changed)
    Q_PROPERTY(QColor secondary MEMBER secondary NOTIFY changed)
    Q_PROPERTY(QColor tertiary MEMBER tertiary NOTIFY changed)
    Q_PROPERTY(QColor accent MEMBER accent NOTIFY changed)
    Q_PROPERTY(QColor onAccent MEMBER onAccent NOTIFY changed)
    Q_PROPERTY(QColor hover MEMBER hover NOTIFY changed)
    Q_PROPERTY(QColor selected MEMBER selected NOTIFY changed)
    Q_PROPERTY(QColor field MEMBER field NOTIFY changed)
    Q_PROPERTY(QColor red MEMBER red NOTIFY changed)
    Q_PROPERTY(QColor green MEMBER green NOTIFY changed)
    Q_PROPERTY(QColor orange MEMBER orange NOTIFY changed)
    Q_PROPERTY(QColor yellow MEMBER yellow NOTIFY changed)
    Q_PROPERTY(QColor purple MEMBER purple NOTIFY changed)
    Q_PROPERTY(QColor blue MEMBER blue NOTIFY changed)
    Q_PROPERTY(QColor gray MEMBER gray NOTIFY changed)
    Q_PROPERTY(QColor added MEMBER added NOTIFY changed)
    Q_PROPERTY(QColor removed MEMBER removed NOTIFY changed)
    Q_PROPERTY(QColor addedPart MEMBER addedPart NOTIFY changed)
    Q_PROPERTY(QColor removedPart MEMBER removedPart NOTIFY changed)
    Q_PROPERTY(QColor emptyHalf MEMBER emptyHalf NOTIFY changed)
    Q_PROPERTY(QColor attachment MEMBER attachment NOTIFY changed)
    Q_PROPERTY(QColor hunk MEMBER hunk NOTIFY changed)
    Q_PROPERTY(QColor found MEMBER found NOTIFY changed)
    Q_PROPERTY(QColor foundCurrent MEMBER foundCurrent NOTIFY changed)
    Q_PROPERTY(QColor composingRange MEMBER composingRange NOTIFY changed)
    Q_PROPERTY(QColor textSelection MEMBER textSelection NOTIFY changed)
    Q_PROPERTY(QColor note MEMBER note NOTIFY changed)
    Q_PROPERTY(QColor noteText MEMBER noteText NOTIFY changed)
    Q_PROPERTY(QColor noteEdge MEMBER noteEdge NOTIFY changed)
    Q_PROPERTY(QColor synKeyword MEMBER synKeyword NOTIFY changed)
    Q_PROPERTY(QColor synString MEMBER synString NOTIFY changed)
    Q_PROPERTY(QColor synNumber MEMBER synNumber NOTIFY changed)
    Q_PROPERTY(QColor synComment MEMBER synComment NOTIFY changed)
    Q_PROPERTY(QColor codeBlock MEMBER codeBlock NOTIFY changed)

public:
    static Theme &shared();

    QString monoFamily() const;
    int monoSize() const { return 12; }
    int fontSize() const { return 13; }
    /// The font code is shown in.
    QFont monoFont() const;
    /// The colour that stands for a file category ("risky", "important"…); grey for anything else.
    Q_INVOKABLE QColor category(const QString &name) const;
    /// A colour at a fraction of its opacity.
    Q_INVOKABLE static QColor fade(QColor color, double opacity);

    bool dark = false;
    QColor window;
    QColor canvas;
    QColor panel;
    QColor card;
    QColor border;
    QColor text;
    QColor secondary;
    QColor tertiary;
    QColor accent;
    QColor onAccent;
    QColor hover;
    QColor selected;
    QColor field;
    QColor red;
    QColor green;
    QColor orange;
    QColor yellow;
    QColor purple;
    QColor blue;
    QColor gray;
    QColor added;
    QColor removed;
    QColor addedPart;
    QColor removedPart;
    QColor emptyHalf;
    QColor attachment;
    QColor hunk;
    QColor found;
    QColor foundCurrent;
    QColor composingRange;
    QColor textSelection;
    QColor note;
    QColor noteText;
    QColor noteEdge;
    QColor synKeyword;
    QColor synString;
    QColor synNumber;
    QColor synComment;
    QColor codeBlock;

signals:
    void changed();

private:
    Theme();
    void apply();
};
