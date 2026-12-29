#pragma once

#include <QObject>
#include <QSettings>

/// Small global preferences, kept between runs.
class Prefs : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool splitDiff READ splitDiff WRITE setSplitDiff NOTIFY splitDiffChanged)
    Q_PROPERTY(bool groupFiles READ groupFiles WRITE setGroupFiles NOTIFY groupFilesChanged)
    Q_PROPERTY(bool hideWhitespace READ hideWhitespace WRITE setHideWhitespace NOTIFY hideWhitespaceChanged)
    Q_PROPERTY(bool dimTests READ dimTests WRITE setDimTests NOTIFY dimTestsChanged)
    Q_PROPERTY(QString claudeModel READ claudeModel WRITE setClaudeModel NOTIFY claudeModelChanged)
    Q_PROPERTY(QString appearance READ appearance WRITE setAppearance NOTIFY appearanceChanged)
    Q_PROPERTY(bool notifyQueuedMerge READ notifyQueuedMerge WRITE setNotifyQueuedMerge NOTIFY notifyQueuedMergeChanged)
    Q_PROPERTY(double sidebarWidth READ sidebarWidth WRITE setSidebarWidth NOTIFY sidebarWidthChanged)

public:
    static Prefs &shared();

    bool splitDiff() const { return flag("splitDiff", false); }
    bool groupFiles() const { return flag("groupFiles", true); }
    bool hideWhitespace() const { return flag("hideWhitespace", false); }
    bool dimTests() const { return flag("dimTests", true); }
    /// An alias passed to `claude --model`; empty uses the CLI's default.
    QString claudeModel() const { return settings.value("claudeModel", "sonnet").toString(); }
    /// "light", "dark", or "system" to follow the desktop's setting.
    QString appearance() const { return settings.value("appearance", "system").toString(); }
    /// Desktop notification when a pull request that was in the merge queue is merged. Off by default.
    bool notifyQueuedMerge() const { return flag("notifyQueuedMerge", false); }
    double sidebarWidth() const { return settings.value("sidebarWidth", 300).toDouble(); }

    void setSplitDiff(bool value) { if (set("splitDiff", value)) emit splitDiffChanged(); }
    void setGroupFiles(bool value) { if (set("groupFiles", value)) emit groupFilesChanged(); }
    void setHideWhitespace(bool value) { if (set("hideWhitespace", value)) emit hideWhitespaceChanged(); }
    void setDimTests(bool value) { if (set("dimTests", value)) emit dimTestsChanged(); }
    void setClaudeModel(const QString &value) { if (set("claudeModel", value)) emit claudeModelChanged(); }
    void setAppearance(const QString &value) { if (set("appearance", value)) emit appearanceChanged(); }
    void setNotifyQueuedMerge(bool value) { if (set("notifyQueuedMerge", value)) emit notifyQueuedMergeChanged(); }
    void setSidebarWidth(double value) { if (set("sidebarWidth", value)) emit sidebarWidthChanged(); }

    /// Everything else the app remembers goes through here too, so it all lands in one place.
    QSettings settings;

signals:
    void splitDiffChanged();
    void groupFilesChanged();
    void hideWhitespaceChanged();
    void dimTestsChanged();
    void claudeModelChanged();
    void appearanceChanged();
    void notifyQueuedMergeChanged();
    void sidebarWidthChanged();

private:
    bool flag(const char *key, bool fallback) const { return settings.value(key, fallback).toBool(); }
    bool set(const char *key, const QVariant &value) {
        if (settings.value(key) == value) return false;
        settings.setValue(key, value);
        return true;
    }
};
