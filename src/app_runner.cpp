#include "app_runner.h"

#include "app_identity.h"
#include "autostart.h"
#include "config.h"
#include "focus_ring.h"
#include "instance_server.h"
#include "single_instance.h"
#include "theme.h"
#include "tray_manager.h"
#include "utils.h"
#include "xcursor.h"
#include "xwm.h"

#include <QApplication>
#include <QObject>
#include <QSocketNotifier>

#include <chrono>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <string>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>

namespace washi {

namespace {

volatile sig_atomic_t g_signalWriteFd = -1;

void handleTerminationSignal(int) {
    const int fd = static_cast<int>(g_signalWriteFd);
    if (fd >= 0) {
        const char byte = 1;
        const ssize_t ignored = ::write(fd, &byte, 1);
        (void)ignored;
    }
}

void waitForXWaylandOnAutostart(bool isAutostart) {
    if (!isAutostart) {
        return;
    }
    const char *sessionType = std::getenv("XDG_SESSION_TYPE");
    if (!sessionType || std::strcmp(sessionType, "wayland") != 0) {
        return;
    }

    constexpr double kHardCapSec = 15.0;
    constexpr double kHeartbeatSec = 5.0;
    constexpr auto kPollSleep = std::chrono::milliseconds(100);

    const char *dispEnv = std::getenv("DISPLAY");
    std::string disp = (dispEnv && *dispEnv) ? dispEnv : ":0";
    if (!disp.empty() && disp.front() == ':') {
        disp.erase(0, 1);
    }
    const std::size_t dotPos = disp.find('.');
    if (dotPos != std::string::npos) {
        disp.resize(dotPos);
    }
    if (disp.empty()) {
        disp = "0";
    }
    const std::string targetSocket = "/tmp/.X11-unix/X" + disp;

    double waited = 0.0;
    double lastLog = 0.0;
    while (waited < kHardCapSec) {
        std::error_code ec;
        if (std::filesystem::exists(targetSocket, ec) ||
            std::filesystem::exists("/tmp/.X11-unix/X0", ec)) {
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            std::cerr << "[washi] XWayland ready after " << waited << "s\n";
            return;
        }
        std::this_thread::sleep_for(kPollSleep);
        waited += 0.1;
        if (waited - lastLog >= kHeartbeatSec) {
            std::cerr << "[washi] waiting for XWayland\xE2\x80\xA6 ("
                      << static_cast<int>(waited) << "s)\n";
            lastLog = waited;
        }
    }

    std::cerr << "[washi] XWayland did not appear within 15 s; continuing "
                 "(positioning may not work this session)\n";
}

void configurePlatformTheme() {
    if (!autostart::isFlatpakRuntime()) {
        ::setenv("QT_QPA_PLATFORMTHEME", "generic", 0);
    }
}

}  // namespace

int runApplication(int argc, char *argv[], const AppLaunchOptions &opts) {
    const char *curPlatform = std::getenv("QT_QPA_PLATFORM");
    const bool isOffscreen = (curPlatform && std::strcmp(curPlatform, "offscreen") == 0);
    if (!isOffscreen) {
        ::setenv("QT_QPA_PLATFORM", "xcb", 1);
    }

    const QString orgName = opts.organizationName.isEmpty()
                                ? QString::fromLatin1(config::kOrgName)
                                : opts.organizationName;
    const QString appName = opts.applicationName.isEmpty()
                                ? QString::fromLatin1(config::kAppName)
                                : opts.applicationName;
    const QString displayName = opts.displayName.isEmpty()
                                    ? QString::fromLatin1(config::kDisplayName)
                                    : opts.displayName;
    QString desktopName = opts.desktopFileName;
    if (desktopName.isEmpty()) {
        desktopName = autostart::isSnapRuntime() ? QStringLiteral("washi_washi")
                                                 : QString::fromLatin1(config::kDesktopFileName);
    }

    const QString channel = autostart::runtimeChannel();
    const std::string requestedAction = single_instance::actionFromArgv(argc, argv);

    single_instance::InstanceClaim claim = single_instance::claimSingleInstance(
        single_instance::instanceKey(
            channel.toStdString(),
            desktopName.toStdString(),
            appName.toStdString()),
        requestedAction);

    if (!claim.isPrimary()) {
        if (!claim.delivered()) {
            std::cerr << "[washi] could not hand the launch request to the running "
                         "instance; it may still be shutting down. Try again.\n";
            return 1;
        }
        std::cerr << "[washi] handing launch request to the running instance\n";
        return 0;
    }
    if (!claim.guardAvailable()) {
        std::cerr << "[washi] running without the single-instance guard; a second "
                     "launch could add a second tray icon\n";
    }

    const std::string startupAction =
        claim.pendingAction().empty() ? requestedAction : claim.pendingAction();
    const bool isAutostart = (startupAction == single_instance::kAutostart);

    waitForXWaylandOnAutostart(isAutostart);
    if (!isOffscreen) {
        (void)xcursor::adoptSessionCursor(isAutostart);
    }
    configurePlatformTheme();

    int sigFds[2] = {-1, -1};
    struct sigaction oldTerm {};
    struct sigaction oldInt {};
    bool sigInstalled = false;
    if (::socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0, sigFds) == 0) {
        g_signalWriteFd = static_cast<sig_atomic_t>(sigFds[0]);
        struct sigaction sa {};
        sa.sa_handler = handleTerminationSignal;
        sigemptyset(&sa.sa_mask);
        sa.sa_flags = SA_RESTART;
        ::sigaction(SIGTERM, &sa, &oldTerm);
        ::sigaction(SIGINT, &sa, &oldInt);
        sigInstalled = true;
    }

    if (!isOffscreen) {
        xwm::endStartupNotification();
    }

    QApplication app(argc, argv);

    QSocketNotifier *sigNotifier = nullptr;
    if (sigInstalled) {
        sigNotifier = new QSocketNotifier(sigFds[1], QSocketNotifier::Read, &app);
        const int readFd = sigFds[1];
        QObject::connect(
            sigNotifier,
            &QSocketNotifier::activated,
            &app,
            [&app, sigNotifier, readFd]() {
                sigNotifier->setEnabled(false);
                char buf[32];
                while (::read(readFd, buf, sizeof(buf)) > 0) {
                }
                app.setProperty("is_quitting", true);
                app.quit();
            });
    }

    if (isAutostart) {
        std::cerr << "[washi] Qt platform: " << app.platformName().toStdString() << "\n";
    }

    initializeApplication(app, orgName, appName, displayName, desktopName);
    app.setWindowIcon(utils::createAppIcon());
    theme::install(app);
    theme::installAppFont(app);

    InstanceServer instanceServer(std::move(claim), &app);
    QObject::connect(
        &app, &QCoreApplication::aboutToQuit, &instanceServer, &InstanceServer::stopListening);

    TrayManagerOptions trayOpts;
    trayOpts.startupAction = QString::fromStdString(startupAction);
    trayOpts.defaultAutostartEnabled = opts.defaultAutostartEnabled;
    TrayManager trayManager(app, trayOpts);

    focus_ring::install(app);
    QObject::connect(
        &instanceServer,
        &InstanceServer::actionReceived,
        &trayManager,
        &TrayManager::handleInstanceAction);

    const int rc = app.exec();
    xwm::closeCachedDisplay();

    if (sigInstalled) {
        if (sigNotifier) {
            sigNotifier->setEnabled(false);
            delete sigNotifier;
            sigNotifier = nullptr;
        }
        ::sigaction(SIGTERM, &oldTerm, nullptr);
        ::sigaction(SIGINT, &oldInt, nullptr);
        g_signalWriteFd = -1;
        ::close(sigFds[0]);
        ::close(sigFds[1]);
    }

    return rc;
}

}  // namespace washi
