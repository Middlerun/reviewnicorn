#include "theme.h"

#include "prefs.h"

#include <QFontDatabase>
#include <QGuiApplication>
#include <QStyleHints>

Theme &Theme::shared() {
    static Theme instance;
    return instance;
}

Theme::Theme() {
    apply();
    connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this, &Theme::apply);
    connect(&Prefs::shared(), &Prefs::appearanceChanged, this, &Theme::apply);
}

void Theme::apply() {
    // The environment variable is for debugging and wins; otherwise the choice in Settings, where
    // "system" follows the desktop.
    QString forced = qEnvironmentVariable("REVIEWNICORN_THEME");
    if (forced.isEmpty() && Prefs::shared().appearance() != QLatin1String("system")) forced = Prefs::shared().appearance();
    dark = forced.isEmpty() ? QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark : forced == QLatin1String("dark");
    // Colours with four byte pairs start with their opacity.
    if (dark) {
        window = QColor::fromString("#232326");
        canvas = QColor::fromString("#1e1e20");
        panel = QColor::fromString("#2a2a2e");
        card = QColor::fromString("#1b1b1d");
        border = QColor::fromString("#3c3c41");
        text = QColor::fromString("#e7e7ea");
        secondary = QColor::fromString("#9c9ca4");
        tertiary = QColor::fromString("#6c6c74");
        accent = QColor::fromString("#0a84ff");
        onAccent = QColor::fromString("#ffffff");
        hover = QColor::fromString("#14ffffff");
        selected = QColor::fromString("#470a84ff");
        field = QColor::fromString("#151517");
        red = QColor::fromString("#ff453a");
        green = QColor::fromString("#30d158");
        orange = QColor::fromString("#ff9f0a");
        yellow = QColor::fromString("#ffd60a");
        purple = QColor::fromString("#bf5af2");
        blue = QColor::fromString("#0a84ff");
        gray = QColor::fromString("#8e8e93");
        added = QColor::fromString("#2930d158");
        removed = QColor::fromString("#29ff453a");
        addedPart = QColor::fromString("#5230d158");
        removedPart = QColor::fromString("#52ff453a");
        emptyHalf = QColor::fromString("#12808080");
        attachment = QColor::fromString("#14808080");
        hunk = QColor::fromString("#1a0a84ff");
        found = QColor::fromString("#8cffd60a");
        foundCurrent = QColor::fromString("#ccff9f0a");
        composingRange = QColor::fromString("#38ffd60a");
        textSelection = QColor::fromString("#660a84ff");
        note = QColor::fromString("#f5e58a");
        noteText = QColor::fromString("#3b3200");
        noteEdge = QColor::fromString("#c9b955");
        synKeyword = QColor::fromString("#fc5fa3");
        synString = QColor::fromString("#fc6a5d");
        synNumber = QColor::fromString("#d0bf69");
        synComment = QColor::fromString("#7f8c98");
        codeBlock = QColor::fromString("#2c2c31");
    } else {
        window = QColor::fromString("#ececee");
        canvas = QColor::fromString("#ffffff");
        panel = QColor::fromString("#e4e4e7");
        card = QColor::fromString("#ffffff");
        border = QColor::fromString("#d4d4d8");
        text = QColor::fromString("#1d1d1f");
        secondary = QColor::fromString("#6b6b72");
        tertiary = QColor::fromString("#a1a1a8");
        accent = QColor::fromString("#0a7aff");
        onAccent = QColor::fromString("#ffffff");
        hover = QColor::fromString("#0f000000");
        selected = QColor::fromString("#380a7aff");
        field = QColor::fromString("#ffffff");
        red = QColor::fromString("#e5382d");
        green = QColor::fromString("#1f9d47");
        orange = QColor::fromString("#e8820c");
        yellow = QColor::fromString("#d9a400");
        purple = QColor::fromString("#a550d6");
        blue = QColor::fromString("#0a7aff");
        gray = QColor::fromString("#8e8e93");
        added = QColor::fromString("#2934c759");
        removed = QColor::fromString("#29ff3b30");
        addedPart = QColor::fromString("#5234c759");
        removedPart = QColor::fromString("#52ff3b30");
        emptyHalf = QColor::fromString("#12808080");
        attachment = QColor::fromString("#14808080");
        hunk = QColor::fromString("#140a7aff");
        found = QColor::fromString("#8cffcc00");
        foundCurrent = QColor::fromString("#ccff9500");
        composingRange = QColor::fromString("#38ffcc00");
        textSelection = QColor::fromString("#590a7aff");
        note = QColor::fromString("#fff3b0");
        noteText = QColor::fromString("#3b3200");
        noteEdge = QColor::fromString("#e6d27a");
        synKeyword = QColor::fromString("#9b2393");
        synString = QColor::fromString("#c41a16");
        synNumber = QColor::fromString("#1c00cf");
        synComment = QColor::fromString("#5d6c79");
        codeBlock = QColor::fromString("#f1f1f4");
    }
    emit changed();
}

QString Theme::monoFamily() const { return QFontDatabase::systemFont(QFontDatabase::FixedFont).family(); }

QFont Theme::monoFont() const {
    QFont font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    font.setPixelSize(monoSize());
    return font;
}

QColor Theme::category(const QString &name) const {
    if (name == QLatin1String("risky")) return red;
    if (name == QLatin1String("important")) return orange;
    if (name == QLatin1String("routine")) return blue;
    return gray;
}

QColor Theme::fade(QColor color, double opacity) {
    color.setAlphaF(float(color.alphaF() * opacity));
    return color;
}
