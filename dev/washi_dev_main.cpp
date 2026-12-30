#include "app_runner.h"

int main(int argc, char *argv[]) {
    washi::AppLaunchOptions opts;
    opts.applicationName = QStringLiteral("washi-dev");
    opts.displayName = QStringLiteral("Washi (Dev)");
    opts.desktopFileName = QStringLiteral("washi-dev");
    opts.defaultAutostartEnabled = false;
    return washi::runApplication(argc, argv, opts);
}
