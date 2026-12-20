#pragma once

#include "analysis.h"
#include "task.h"

#include <QObject>
#include <QVariantList>

class PRStore;

/// One conversation with Claude about a file or hunk. It lasts as long as the PR stays open in the app.
class AskSession : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString title MEMBER title CONSTANT)
    /// Each message is `{isUser, text}`.
    Q_PROPERTY(QVariantList messages READ messageList NOTIFY messagesChanged)
    /// What is happening while an answer is on its way; empty when idle.
    Q_PROPERTY(QString status MEMBER status NOTIFY statusChanged)
    Q_PROPERTY(QString error MEMBER error NOTIFY statusChanged)

public:
    AskSession(PRStore *store, QString title, QString focus);

    Q_INVOKABLE void send(QString question);
    /// Gives up on the answer that is on its way.
    Q_INVOKABLE void stop();
    QVariantList messageList() const;

signals:
    void messagesChanged();
    void statusChanged();

private:
    Task<void> answer(QString question, QList<Ask::Message> history, CancelToken cancel);
    void setStatus(const QString &text, const QString &failure = {});

    PRStore *store;
    QString title;
    /// The diff the conversation is about, as given to Claude.
    QString focus;
    QList<Ask::Message> messages;
    QString status;
    QString error;
    CancelToken cancel;
};
