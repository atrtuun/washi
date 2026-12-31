#include "sni_suppressor.h"

#include "autostart.h"
#include "config.h"
#include "utils.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusMetaType>
#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QMetaObject>
#include <QPixmap>
#include <QVariant>
#include <QtEndian>

#include <array>
#include <cstring>
#include <mutex>
#include <unistd.h>

namespace washi::sni {

namespace {

constexpr std::array<int, 3> kFallbackPixmapSizes = {22, 32, 48};

QString findBundledAssetsDir(const QString &appDir) {
    if (appDir.isEmpty()) {
        return {};
    }
    const QString symbolicFile = QStringLiteral("%1.svg")
                                     .arg(QLatin1String(config::kTraySymbolicIconName));
    const QString hicolorRel = QStringLiteral("hicolor/scalable/apps/%1").arg(symbolicFile);
    const QStringList candidates = {
        QDir(appDir).filePath(QStringLiteral("../share/washi/assets")),
        QDir(appDir).filePath(QStringLiteral("../assets")),
        QDir(appDir).filePath(QStringLiteral("../../assets")),
    };
    for (const QString &cand : candidates) {
        const QString clean = QDir::cleanPath(cand);
        const QDir dir(clean);
        if (QFileInfo::exists(dir.filePath(symbolicFile)) ||
            QFileInfo::exists(dir.filePath(hicolorRel)) ||
            QFileInfo::exists(dir.filePath(QStringLiteral("tray_icon.png")))) {
            return clean;
        }
    }
    return {};
}

}  // namespace

QDBusArgument &operator<<(QDBusArgument &arg, const SniPixmap &pixmap) {
    arg.beginStructure();
    arg << pixmap.width << pixmap.height << pixmap.data;
    arg.endStructure();
    return arg;
}

const QDBusArgument &operator>>(const QDBusArgument &arg, SniPixmap &pixmap) {
    arg.beginStructure();
    arg >> pixmap.width >> pixmap.height >> pixmap.data;
    arg.endStructure();
    return arg;
}

void registerSniMetaTypes() {
    static std::once_flag once;
    std::call_once(once, []() {
        qDBusRegisterMetaType<SniPixmap>();
        qDBusRegisterMetaType<SniPixmapList>();
    });
}

QString resolveIconThemePath(
    const QString &appDir,
    bool isFlatpak,
    const QStringList &xdgDataDirs) {
    if (isFlatpak) {
        return {};
    }
    if (utils::hasInstalledSymbolicTrayIcon(xdgDataDirs)) {
        return {};
    }
    return findBundledAssetsDir(appDir);
}

SniPixmapList buildFallbackIconPixmaps() {
    SniPixmapList list;
    list.reserve(static_cast<qsizetype>(kFallbackPixmapSizes.size()));
    for (const int px : kFallbackPixmapSizes) {
        const QPixmap pm = utils::appIconPixmap(px, 1.0);
        if (pm.isNull()) {
            continue;
        }
        const QImage img = pm.toImage().convertToFormat(QImage::Format_ARGB32);
        if (img.isNull()) {
            continue;
        }
        const int w = img.width();
        const int h = img.height();
        QByteArray bytes(w * h * 4, Qt::Uninitialized);
        char *dst = bytes.data();
        for (int y = 0; y < h; ++y) {
            const auto *row = reinterpret_cast<const QRgb *>(img.constScanLine(y));
            for (int x = 0; x < w; ++x) {
                const quint32 bePixel = qToBigEndian<quint32>(static_cast<quint32>(row[x]));
                std::memcpy(dst, &bePixel, sizeof(bePixel));
                dst += sizeof(bePixel);
            }
        }
        list.push_back(SniPixmap{w, h, std::move(bytes)});
    }
    return list;
}

StatusNotifierItemActivationSuppressor::StatusNotifierItemActivationSuppressor(
    QObject *parent, QObject *originalAdaptor)
    : QDBusAbstractAdaptor(parent), m_orig(originalAdaptor) {
    registerSniMetaTypes();
    setAutoRelaySignals(true);
}

QString StatusNotifierItemActivationSuppressor::category() const {
    const QVariant v = m_orig ? m_orig->property("Category") : QVariant();
    const QString s = v.toString();
    return s.isEmpty() ? QStringLiteral("ApplicationStatus") : s;
}

QString StatusNotifierItemActivationSuppressor::id() const {
    const QVariant v = m_orig ? m_orig->property("Id") : QVariant();
    const QString s = v.toString();
    return s.isEmpty() ? QStringLiteral("washi") : s;
}

QString StatusNotifierItemActivationSuppressor::title() const {
    const QVariant v = m_orig ? m_orig->property("Title") : QVariant();
    const QString s = v.toString();
    return s.isEmpty() ? QStringLiteral("Washi") : s;
}

QString StatusNotifierItemActivationSuppressor::status() const {
    const QVariant v = m_orig ? m_orig->property("Status") : QVariant();
    const QString s = v.toString();
    return s.isEmpty() ? QStringLiteral("Active") : s;
}

int StatusNotifierItemActivationSuppressor::windowId() const {
    const QVariant v = m_orig ? m_orig->property("WindowId") : QVariant();
    return v.isValid() ? v.toInt() : 0;
}

QString StatusNotifierItemActivationSuppressor::iconThemePath() const {
    if (autostart::isFlatpakRuntime()) {
        return {};
    }
    if (m_orig) {
        const QString s = m_orig->property("IconThemePath").toString();
        if (!s.isEmpty()) {
            return s;
        }
    }
    return resolveIconThemePath(QCoreApplication::applicationDirPath(), false, {});
}

QString StatusNotifierItemActivationSuppressor::iconName() const {
    const QVariant v = m_orig ? m_orig->property("IconName") : QVariant();
    const QString s = v.toString();
    return s.isEmpty() ? QString::fromLatin1(config::kTraySymbolicIconName) : s;
}

SniPixmapList StatusNotifierItemActivationSuppressor::iconPixmap() const {
    if (m_orig) {
        const QVariant v = m_orig->property("IconPixmap");
        if (v.canConvert<SniPixmapList>()) {
            const SniPixmapList origList = v.value<SniPixmapList>();
            if (!origList.isEmpty()) {
                return origList;
            }
        }
    }
    if (!m_cachedFallbackPixmaps.has_value()) {
        m_cachedFallbackPixmaps = buildFallbackIconPixmaps();
    }
    return *m_cachedFallbackPixmaps;
}

QDBusObjectPath StatusNotifierItemActivationSuppressor::menu() const {
    if (m_orig) {
        const QVariant v = m_orig->property("Menu");
        if (v.canConvert<QDBusObjectPath>()) {
            return v.value<QDBusObjectPath>();
        }
    }
    return QDBusObjectPath(QStringLiteral("/MenuBar"));
}

bool StatusNotifierItemActivationSuppressor::itemIsMenu() const {
    return true;
}

QString StatusNotifierItemActivationSuppressor::overlayIconName() const {
    return m_orig ? m_orig->property("OverlayIconName").toString() : QString();
}

QString StatusNotifierItemActivationSuppressor::attentionIconName() const {
    return m_orig ? m_orig->property("AttentionIconName").toString() : QString();
}

QString StatusNotifierItemActivationSuppressor::attentionMovieName() const {
    return m_orig ? m_orig->property("AttentionMovieName").toString() : QString();
}

void StatusNotifierItemActivationSuppressor::ContextMenu(int x, int y) {
    if (m_orig) {
        QMetaObject::invokeMethod(
            m_orig, "ContextMenu", Qt::DirectConnection, Q_ARG(int, x), Q_ARG(int, y));
    }
}

void StatusNotifierItemActivationSuppressor::SecondaryActivate(int x, int y) {
    if (m_orig) {
        QMetaObject::invokeMethod(
            m_orig,
            "SecondaryActivate",
            Qt::DirectConnection,
            Q_ARG(int, x),
            Q_ARG(int, y));
    }
}

void StatusNotifierItemActivationSuppressor::Scroll(int delta, const QString &orientation) {
    if (m_orig) {
        QMetaObject::invokeMethod(
            m_orig,
            "Scroll",
            Qt::DirectConnection,
            Q_ARG(int, delta),
            Q_ARG(QString, orientation));
    }
}

bool installSniActivationSuppressor() {
    registerSniMetaTypes();
    const qint64 pid = static_cast<qint64>(::getpid());
    bool attachedAny = false;
    for (int instance = 1; instance <= 20; ++instance) {
        const QString connName =
            QStringLiteral("org.kde.StatusNotifierItem-%1-%2").arg(pid).arg(instance);
        QDBusConnection conn(connName);
        if (!conn.isConnected()) {
            continue;
        }
        QObject *obj = conn.objectRegisteredAt(QStringLiteral("/StatusNotifierItem"));
        if (!obj) {
            continue;
        }
        if (obj->property("_sni_activation_suppressor_installed").toBool()) {
            attachedAny = true;
            continue;
        }
        QObject *origAdaptor = nullptr;
        for (QObject *child : obj->children()) {
            if (QString::fromLatin1(child->metaObject()->className()) ==
                QLatin1String("QStatusNotifierItemAdaptor")) {
                origAdaptor = child;
                break;
            }
        }
        new StatusNotifierItemActivationSuppressor(obj, origAdaptor);
        obj->setProperty("_sni_activation_suppressor_installed", true);
        attachedAny = true;
    }
    return attachedAny;
}

}  // namespace washi::sni
