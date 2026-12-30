#include "sni_suppressor.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDir>
#include <QFileInfo>
#include <QMetaObject>
#include <QVariant>

#include <unistd.h>

namespace washi::sni {

namespace {

QString resolveAssetsThemeDir() {
    const QString appDir = QCoreApplication::applicationDirPath();
    if (!appDir.isEmpty()) {
        const QStringList candidates = {
            QDir(appDir).filePath(QStringLiteral("../share/washi/assets")),
            QDir(appDir).filePath(QStringLiteral("../assets")),
            QDir(appDir).filePath(QStringLiteral("../../assets")),
        };
        for (const QString &cand : candidates) {
            const QString clean = QDir::cleanPath(cand);
            if (QFileInfo::exists(QDir(clean).filePath(QStringLiteral("tray_icon.png")))) {
                return clean;
            }
        }
    }
    return {};
}

}  // namespace

StatusNotifierItemActivationSuppressor::StatusNotifierItemActivationSuppressor(
    QObject *parent, QObject *originalAdaptor)
    : QDBusAbstractAdaptor(parent), m_orig(originalAdaptor) {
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
    if (m_orig) {
        const QString s = m_orig->property("IconThemePath").toString();
        if (!s.isEmpty()) {
            return s;
        }
    }
    return resolveAssetsThemeDir();
}

QString StatusNotifierItemActivationSuppressor::iconName() const {
    const QVariant v = m_orig ? m_orig->property("IconName") : QVariant();
    const QString s = v.toString();
    return s.isEmpty() ? QStringLiteral("tray_icon") : s;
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
