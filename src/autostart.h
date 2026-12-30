#pragma once

#include <QString>
#include <QStringList>

namespace washi::autostart {

bool isSnapRuntime();
bool isFlatpakRuntime();
QString runtimeChannel();

QString desktopPath();
QString shSingleQuote(const QString &s);
QString xdgQuote(const QString &s);
QString execLine(const QString &executableOverride = {});

bool isEnabled();
void setEnabled(bool enabled, const QString &executableOverride = {});

}  // namespace washi::autostart
