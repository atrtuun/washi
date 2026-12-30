#pragma once

#include <QString>

namespace washi {

struct AppLaunchOptions {
    QString organizationName;
    QString applicationName;
    QString displayName;
    QString desktopFileName;
    bool defaultAutostartEnabled = true;
};

int runApplication(int argc, char *argv[], const AppLaunchOptions &opts = {});

}  // namespace washi
