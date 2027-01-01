#include "autostart.h"

#include "app_identity.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>

#include <stdexcept>
#include <unistd.h>

namespace washi::autostart {

namespace {

inline constexpr const char *kOwnSnapName = "washi";
inline constexpr const char *kOwnSnapApp = "washi";
inline constexpr const char *kOwnFlatpakId = "io.github.atrtuun.washi";

QString readFlatpakInfo() {
    QFile f(QStringLiteral("/.flatpak-info"));
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return {};
    }
    return QString::fromUtf8(f.readAll());
}

QString autostartDir() {
    const QString base = qEnvironmentVariable("XDG_CONFIG_HOME");
    const QString root = base.isEmpty() ? (QDir::homePath() + QStringLiteral("/.config")) : base;
    return QDir(root).filePath(QStringLiteral("autostart"));
}

QString resolveExecutablePath(const QString &overridePath) {
    if (!overridePath.isEmpty()) {
        return overridePath;
    }
    const QString appPath = QCoreApplication::applicationFilePath();
    if (!appPath.isEmpty() && ::access(appPath.toUtf8().constData(), X_OK) == 0) {
        return appPath;
    }
    char buf[4096] {};
    const ssize_t len = ::readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (len > 0) {
        buf[len] = '\0';
        const QString exe = QString::fromUtf8(buf);
        if (::access(exe.toUtf8().constData(), X_OK) == 0) {
            return exe;
        }
    }
    throw std::runtime_error("Cannot resolve a valid executable entrypoint for autostart");
}

QStringList execArgv(const QString &executableOverride) {
    if (isSnapRuntime()) {
        const QString snapBin = (QString::fromLatin1(kOwnSnapName) == QString::fromLatin1(kOwnSnapApp))
                                    ? QStringLiteral("/snap/bin/%1").arg(QLatin1String(kOwnSnapName))
                                    : QStringLiteral("/snap/bin/%1.%2")
                                          .arg(QLatin1String(kOwnSnapName), QLatin1String(kOwnSnapApp));
        return {snapBin, QStringLiteral("--autostart")};
    }
    if (isFlatpakRuntime()) {
        return {
            QStringLiteral("flatpak"),
            QStringLiteral("run"),
            QString::fromLatin1(kOwnFlatpakId),
            QStringLiteral("--autostart"),
        };
    }
    return {resolveExecutablePath(executableOverride), QStringLiteral("--autostart")};
}

}  // namespace

bool isSnapRuntime() {
    return qEnvironmentVariable("SNAP_NAME") == QLatin1String(kOwnSnapName);
}

bool isFlatpakRuntime() {
    const QString flatpakId = qEnvironmentVariable("FLATPAK_ID");
    if (!flatpakId.isEmpty()) {
        return flatpakId == QLatin1String(kOwnFlatpakId);
    }
    const QString info = readFlatpakInfo();
    const QString target = QStringLiteral("name=%1").arg(QLatin1String(kOwnFlatpakId));
    for (const QString &line : info.split(QLatin1Char('\n'))) {
        if (line.trimmed() == target) {
            return true;
        }
    }
    return false;
}

QString runtimeChannel() {
    if (isSnapRuntime()) {
        return QStringLiteral("snap");
    }
    if (isFlatpakRuntime()) {
        return QStringLiteral("flatpak");
    }
    return QStringLiteral("native");
}

QString desktopPath() {
    QGuiApplication *app = currentApplication();
    return QDir(autostartDir()).filePath(app->applicationName() + QStringLiteral(".desktop"));
}

QString shSingleQuote(const QString &s) {
    QString quoted = s;
    quoted.replace(QLatin1Char('\''), QStringLiteral("'\\''"));
    return QLatin1Char('\'') + quoted + QLatin1Char('\'');
}

QString xdgQuote(const QString &s) {
    QString escaped = s;
    escaped.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
    escaped.replace(QLatin1Char('"'), QStringLiteral("\\\""));
    escaped.replace(QLatin1Char('$'), QStringLiteral("\\$"));
    escaped.replace(QLatin1Char('`'), QStringLiteral("\\`"));
    return QLatin1Char('"') + escaped + QLatin1Char('"');
}

QString execLine(const QString &executableOverride) {
    const QStringList argv = execArgv(executableOverride);
    if (isSnapRuntime() || isFlatpakRuntime()) {
        return argv.join(QLatin1Char(' '));
    }

    const QString binary = argv.first();
    const QString desktop = desktopPath();
    QStringList quotedArgv;
    quotedArgv.reserve(argv.size());
    for (const QString &arg : argv) {
        quotedArgv.append(shSingleQuote(arg));
    }
    const QString inner = QStringLiteral("if [ -x %1 ]; then exec %2; else rm -f %3; fi")
                              .arg(shSingleQuote(binary),
                                   quotedArgv.join(QLatin1Char(' ')),
                                   shSingleQuote(desktop));
    return QStringLiteral("/bin/sh -c ") + xdgQuote(inner);
}

bool isEnabled() {
    return QFileInfo(desktopPath()).isFile();
}

void setEnabled(bool enabled, const QString &executableOverride) {
    const QString path = desktopPath();
    if (enabled) {
        QGuiApplication *app = currentApplication();
        const QString displayName = app->applicationDisplayName().isEmpty()
                                        ? app->applicationName()
                                        : app->applicationDisplayName();
        const QString contents =
            QStringLiteral("[Desktop Entry]\n"
                           "Type=Application\n"
                           "Name=%1\n"
                           "Exec=%2\n"
                           "X-GNOME-Autostart-enabled=true\n"
                           "X-LXQt-Need-Tray=true\n"
                           "Terminal=false\n"
                           "Categories=Utility;\n")
                .arg(displayName, execLine(executableOverride));
        const QByteArray bytes = contents.toUtf8();

        QFile existing(path);
        if (existing.open(QIODevice::ReadOnly)) {
            if (existing.readAll() == bytes) {
                return;
            }
            existing.close();
        }

        const QFileInfo fi(path);
        if (!fi.dir().exists()) {
            if (!QDir().mkpath(fi.absolutePath())) {
                throw std::runtime_error("Failed to create autostart directory");
            }
        }
        QFile out(path);
        if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            throw std::runtime_error("Failed to write autostart desktop entry");
        }
        if (out.write(bytes) != bytes.size()) {
            throw std::runtime_error("Failed to write full autostart desktop entry");
        }
    } else {
        QFile::remove(path);
    }
}

}  // namespace washi::autostart
