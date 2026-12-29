#pragma once

#include <QString>

/// Platform desktop notifications, using the tools each desktop already has.
namespace Notifier {

/// Shows a notification. Does nothing when no suitable notifier is available.
void show(const QString &title, const QString &body);

} // namespace Notifier
