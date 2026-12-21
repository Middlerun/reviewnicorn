#include "asksession.h"

#include "claude.h"
#include "prefs.h"
#include "prstore.h"
#include "repomanager.h"

#include <QFile>
#include <QPointer>

AskSession::AskSession(PRStore *store, QString title, QString focus)
    : QObject(store), store(store), title(std::move(title)), focus(std::move(focus)) {}

QVariantList AskSession::messageList() const {
    QVariantList list;
    for (const Ask::Message &message : messages) list.append(QVariantMap{{"isUser", message.isUser}, {"text", message.text}});
    return list;
}

void AskSession::setStatus(const QString &text, const QString &failure) {
    status = text;
    error = failure;
    emit statusChanged();
}

void AskSession::send(QString question) {
    const QString text = question.trimmed();
    if (text.isEmpty() || !status.isEmpty() || !store->details) return;
    const QList<Ask::Message> history = messages;
    messages.append({true, text});
    emit messagesChanged();
    // Dev aid: REVIEWNICORN_MOCK_ANSWER=<file> answers every question with that file's text, without
    // Claude, so the way answers are drawn can be looked at.
    if (const QString canned = qEnvironmentVariable("REVIEWNICORN_MOCK_ANSWER"); !canned.isEmpty()) {
        QFile file(canned);
        if (file.open(QIODevice::ReadOnly)) messages.append({false, QString::fromUtf8(file.readAll())});
        emit messagesChanged();
        return;
    }
    setStatus(QStringLiteral("Preparing…"));
    cancel = CancelToken();
    answer(text, history, cancel);
}

void AskSession::stop() {
    if (status.isEmpty()) return;
    cancel.cancel();
    setStatus({});
}

Task<void> AskSession::answer(QString question, QList<Ask::Message> history, CancelToken cancel) {
    const PRDetails details = *store->details;
    const QList<PRFile> files = store->files;
    QString failure;
    try {
        const QPointer<AskSession> self(this);
        const QString worktree = co_await RepoManager::worktree(store->ref, details.headSHA, [self, cancel](QString message) {
            if (self && !cancel.cancelled() && !self->status.isEmpty()) self->setStatus(message);
        }, cancel);
        cancel.check();
        setStatus(QStringLiteral("Thinking…"));
        const QString prompt = Ask::prompt(question, history, focus, details, files);
        const QString reply = co_await Claude::answer(prompt, Prefs::shared().claudeModel(), worktree, cancel);
        cancel.check();
        messages.append({false, reply});
        emit messagesChanged();
    } catch (const Cancelled &) {
        co_return;
    } catch (const std::exception &error) {
        failure = describe(error);
    }
    if (!cancel.cancelled()) setStatus({}, failure);
}
