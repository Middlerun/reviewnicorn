#include "notifier.h"

#include <QProcess>
#include <QStandardPaths>

#if defined(Q_OS_MACOS)
namespace {

QString appleScriptString(QString value) {
    value.replace(u'\\', QStringLiteral("\\\\"));
    value.replace(u'"', QStringLiteral("\\\""));
    value.replace(u'\n', u' ');
    value.replace(u'\r', u' ');
    for (QChar &character : value) {
        if (character.unicode() < 0x20) character = u' ';
    }
    return value;
}

} // namespace
#endif

void Notifier::show(const QString &title, const QString &body) {
#if defined(Q_OS_MACOS)
    const QString script = QStringLiteral("display notification \"%1\" with title \"%2\"")
                               .arg(appleScriptString(body), appleScriptString(title));
    QProcess::startDetached(QStringLiteral("/usr/bin/osascript"), {QStringLiteral("-e"), script});
#elif defined(Q_OS_WIN)
    // A constant script; the title and body arrive as base64 arguments so no PR text is parsed as code.
    const QString script = QStringLiteral(
        "$t=[Text.Encoding]::UTF8.GetString([Convert]::FromBase64String($args[0]));"
        "$b=[Text.Encoding]::UTF8.GetString([Convert]::FromBase64String($args[1]));"
        "[Windows.UI.Notifications.ToastNotificationManager,Windows.UI.Notifications,ContentType=WindowsRuntime]|Out-Null;"
        "$x=[Windows.UI.Notifications.ToastNotificationManager]::GetTemplateContent("
        "[Windows.UI.Notifications.ToastTemplateType]::ToastText02);"
        "$n=$x.GetElementsByTagName('text');"
        "$n.Item(0).AppendChild($x.CreateTextNode($t))|Out-Null;"
        "$n.Item(1).AppendChild($x.CreateTextNode($b))|Out-Null;"
        "[Windows.UI.Notifications.ToastNotificationManager]::CreateToastNotifier('Reviewnicorn').Show("
        "[Windows.UI.Notifications.ToastNotification]::new($x))");
    const QString powershell = QStandardPaths::findExecutable(QStringLiteral("powershell"));
    if (!powershell.isEmpty()) {
        QProcess::startDetached(powershell, {
            QStringLiteral("-NoProfile"), QStringLiteral("-NonInteractive"), QStringLiteral("-Command"), script,
            QString::fromLatin1(title.toUtf8().toBase64()), QString::fromLatin1(body.toUtf8().toBase64()),
        });
    }
#else
    if (const QString notifySend = QStandardPaths::findExecutable(QStringLiteral("notify-send")); !notifySend.isEmpty()) {
        QProcess::startDetached(notifySend, {
            QStringLiteral("--app-name"), QStringLiteral("Reviewnicorn"), QStringLiteral("--"), title, body,
        });
    } else if (const QString kdialog = QStandardPaths::findExecutable(QStringLiteral("kdialog")); !kdialog.isEmpty()) {
        QProcess::startDetached(kdialog, {
            QStringLiteral("--title"), title, QStringLiteral("--passivepopup"), body, QStringLiteral("8"),
        });
    }
#endif
}
