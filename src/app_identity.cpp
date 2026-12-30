#include "app_identity.h"

#include <QVariant>
#include <stdexcept>

namespace washi {

void initializeApplication(
    QGuiApplication &app,
    const QString &organizationName,
    const QString &applicationName,
    const QString &displayName,
    const QString &desktopFileName) {
    if (organizationName.isEmpty() || applicationName.isEmpty()) {
        throw std::invalid_argument("Organization and application names must be non-empty");
    }
    app.setOrganizationName(organizationName);
    app.setApplicationName(applicationName);
    app.setApplicationDisplayName(displayName.isEmpty() ? applicationName : displayName);
    app.setDesktopFileName(desktopFileName.isEmpty() ? applicationName : desktopFileName);
    app.setProperty(kIdentityInitializedProperty, true);
}

QGuiApplication *currentApplication() {
    auto *app = qobject_cast<QGuiApplication *>(QCoreApplication::instance());
    if (!app || !app->property(kIdentityInitializedProperty).toBool() ||
        app->organizationName().isEmpty() || app->applicationName().isEmpty()) {
        throw std::runtime_error(
            "Initialize the Qt application identity before using app settings or paths");
    }
    return app;
}

std::unique_ptr<QSettings> appSettings() {
    QGuiApplication *app = currentApplication();
    return std::make_unique<QSettings>(app->organizationName(), app->applicationName());
}

}  // namespace washi
