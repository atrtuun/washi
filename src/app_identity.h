#pragma once

#include <QGuiApplication>
#include <QSettings>
#include <QString>
#include <memory>

namespace washi {

inline constexpr const char *kIdentityInitializedProperty =
    "washiApplicationIdentityInitialized";

void initializeApplication(
    QGuiApplication &app,
    const QString &organizationName,
    const QString &applicationName,
    const QString &displayName,
    const QString &desktopFileName);

QGuiApplication *currentApplication();
std::unique_ptr<QSettings> appSettings();

}  // namespace washi
