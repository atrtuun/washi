#include "motion.h"

#include "qt_compat.h"

#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusMessage>
#include <QDBusVariant>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>

#include <chrono>
#include <mutex>
#include <optional>

namespace washi::motion {

namespace {

constexpr double kCacheTtlSec = 2.0;

std::mutex g_cacheMutex;
bool g_hasCache = false;
std::chrono::steady_clock::time_point g_cacheTime;
bool g_cachedValue = false;

bool preferPortalSettings() {
    if (!qEnvironmentVariableIsEmpty("FLATPAK_ID")) {
        return true;
    }
    if (qEnvironmentVariable("SNAP_NAME") != QLatin1String("washi")) {
        return false;
    }
    const QString snap = qEnvironmentVariable("SNAP");
    return !snap.isEmpty() &&
           !QFileInfo::exists(QDir(snap).filePath(QStringLiteral("gnome-platform")));
}

std::optional<bool> unwrapDbusBool(const QVariant &value) {
    QVariant curr = value;
    for (int i = 0; i < 3; ++i) {
        if (curr.typeId() == QMetaType::Bool) {
            return curr.toBool();
        }
        if (curr.canConvert<QDBusVariant>()) {
            curr = curr.value<QDBusVariant>().variant();
        } else {
            break;
        }
    }
    if (curr.typeId() == QMetaType::Bool) {
        return curr.toBool();
    }
    return std::nullopt;
}

std::optional<bool> portalPrefersReducedMotion() {
    const QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        return std::nullopt;
    }
    QDBusInterface iface(
        QStringLiteral("org.freedesktop.portal.Desktop"),
        QStringLiteral("/org/freedesktop/portal/desktop"),
        QStringLiteral("org.freedesktop.portal.Settings"),
        bus);
    if (!iface.isValid()) {
        return std::nullopt;
    }
    const QDBusMessage reply = iface.call(
        QStringLiteral("Read"),
        QStringLiteral("org.gnome.desktop.interface"),
        QStringLiteral("enable-animations"));
    if (reply.type() == QDBusMessage::ErrorMessage) {
        return std::nullopt;
    }
    const QVariantList args = reply.arguments();
    if (args.isEmpty()) {
        return std::nullopt;
    }
    const auto enabled = unwrapDbusBool(args.first());
    if (!enabled.has_value()) {
        return std::nullopt;
    }
    return !(*enabled);
}

QString gsettingsExecutable() {
    const QString found = QStandardPaths::findExecutable(QStringLiteral("gsettings"));
    if (!found.isEmpty()) {
        return found;
    }
    const QString snap = qEnvironmentVariable("SNAP");
    if (!snap.isEmpty()) {
        const QString cand =
            QDir(snap).filePath(QStringLiteral("gnome-platform/usr/bin/gsettings"));
        const QFileInfo fi(cand);
        if (fi.isFile() && fi.isExecutable()) {
            return cand;
        }
    }
    return {};
}

std::optional<bool> gsettingsPrefersReducedMotion() {
    const QString exe = gsettingsExecutable();
    if (exe.isEmpty()) {
        return std::nullopt;
    }
    QProcess proc;
    proc.start(
        exe,
        {
            QStringLiteral("get"),
            QStringLiteral("org.gnome.desktop.interface"),
            QStringLiteral("enable-animations"),
        });
    if (!proc.waitForFinished(1000) || proc.exitStatus() != QProcess::NormalExit ||
        proc.exitCode() != 0) {
        return std::nullopt;
    }
    QString val = QString::fromUtf8(proc.readAllStandardOutput()).trimmed();
    if (val.size() >= 2 &&
        ((val.front() == QLatin1Char('\'') && val.back() == QLatin1Char('\'')) ||
         (val.front() == QLatin1Char('"') && val.back() == QLatin1Char('"')))) {
        val = val.mid(1, val.size() - 2);
    }
    val = val.toLower();
    if (val == QLatin1String("false")) {
        return true;
    }
    if (val == QLatin1String("true")) {
        return false;
    }
    return std::nullopt;
}

std::optional<bool> kdePrefersReducedMotion() {
    const QString configHome = qEnvironmentVariable("XDG_CONFIG_HOME");
    const QString base =
        configHome.isEmpty() ? (QDir::homePath() + QStringLiteral("/.config")) : configHome;
    const QString path = QDir(base).filePath(QStringLiteral("kdeglobals"));
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return std::nullopt;
    }
    return parseKdeGlobalsReducedMotion(QString::fromUtf8(file.readAll()));
}

bool detect() {
    if (compat::qtPrefersReducedMotion()) {
        return true;
    }
    const QString desktop = qEnvironmentVariable("XDG_CURRENT_DESKTOP").toUpper();
    if (desktop.contains(QLatin1String("KDE")) || desktop.contains(QLatin1String("PLASMA"))) {
        return kdePrefersReducedMotion().value_or(false);
    }
    if (preferPortalSettings()) {
        if (auto p = portalPrefersReducedMotion()) {
            return *p;
        }
        if (auto g = gsettingsPrefersReducedMotion()) {
            return *g;
        }
        return kdePrefersReducedMotion().value_or(false);
    }
    if (auto g = gsettingsPrefersReducedMotion()) {
        return *g;
    }
    if (auto p = portalPrefersReducedMotion()) {
        return *p;
    }
    return kdePrefersReducedMotion().value_or(false);
}

}  // namespace

std::optional<bool> parseKdeGlobalsReducedMotion(const QString &iniText) {
    bool inKdeSection = false;
    for (const QString &rawLine : iniText.split(QLatin1Char('\n'))) {
        const QString line = rawLine.trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('#')) ||
            line.startsWith(QLatin1Char(';'))) {
            continue;
        }
        if (line.startsWith(QLatin1Char('[')) && line.endsWith(QLatin1Char(']'))) {
            inKdeSection = (line.mid(1, line.size() - 2).trimmed() == QLatin1String("KDE"));
            continue;
        }
        if (!inKdeSection) {
            continue;
        }
        const int eq = line.indexOf(QLatin1Char('='));
        if (eq <= 0) {
            continue;
        }
        if (line.left(eq).trimmed() == QLatin1String("AnimationDurationFactor")) {
            bool ok = false;
            const double factor = line.mid(eq + 1).trimmed().toDouble(&ok);
            if (ok) {
                return factor <= 0.0;
            }
            return std::nullopt;
        }
    }
    return std::nullopt;
}

bool reducedMotionEnabled() {
    const QString overrideVal = qEnvironmentVariable("WASHI_REDUCED_MOTION").trimmed().toLower();
    if (!overrideVal.isEmpty()) {
        if (overrideVal == QLatin1String("1") || overrideVal == QLatin1String("true") ||
            overrideVal == QLatin1String("yes") || overrideVal == QLatin1String("on")) {
            return true;
        }
        if (overrideVal == QLatin1String("0") || overrideVal == QLatin1String("false") ||
            overrideVal == QLatin1String("no") || overrideVal == QLatin1String("off")) {
            return false;
        }
    }

    const auto now = std::chrono::steady_clock::now();
    {
        std::lock_guard<std::mutex> lock(g_cacheMutex);
        if (g_hasCache &&
            std::chrono::duration<double>(now - g_cacheTime).count() < kCacheTtlSec) {
            return g_cachedValue;
        }
    }

    const bool detected = detect();
    std::lock_guard<std::mutex> lock(g_cacheMutex);
    g_hasCache = true;
    g_cacheTime = std::chrono::steady_clock::now();
    g_cachedValue = detected;
    return detected;
}

void clearCache() {
    std::lock_guard<std::mutex> lock(g_cacheMutex);
    g_hasCache = false;
}

}  // namespace washi::motion
