#pragma once

#include <QByteArray>
#include <QDBusAbstractAdaptor>
#include <QDBusArgument>
#include <QDBusObjectPath>
#include <QList>
#include <QMetaType>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

#include <optional>

namespace washi::sni {

struct SniPixmap {
    int width = 0;
    int height = 0;
    QByteArray data;
};
using SniPixmapList = QList<SniPixmap>;

QDBusArgument &operator<<(QDBusArgument &arg, const SniPixmap &pixmap);
const QDBusArgument &operator>>(const QDBusArgument &arg, SniPixmap &pixmap);

void registerSniMetaTypes();
QString resolveIconThemePath(
    const QString &appDir,
    bool isFlatpak,
    const QStringList &xdgDataDirs = {});
SniPixmapList buildFallbackIconPixmaps();

class StatusNotifierItemActivationSuppressor : public QDBusAbstractAdaptor {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.kde.StatusNotifierItem")

    Q_PROPERTY(QString Category READ category)
    Q_PROPERTY(QString Id READ id)
    Q_PROPERTY(QString Title READ title)
    Q_PROPERTY(QString Status READ status)
    Q_PROPERTY(int WindowId READ windowId)
    Q_PROPERTY(QString IconThemePath READ iconThemePath)
    Q_PROPERTY(QString IconName READ iconName)
    Q_PROPERTY(washi::sni::SniPixmapList IconPixmap READ iconPixmap)
    Q_PROPERTY(QDBusObjectPath Menu READ menu)
    Q_PROPERTY(bool ItemIsMenu READ itemIsMenu)
    Q_PROPERTY(QString OverlayIconName READ overlayIconName)
    Q_PROPERTY(QString AttentionIconName READ attentionIconName)
    Q_PROPERTY(QString AttentionMovieName READ attentionMovieName)

public:
    explicit StatusNotifierItemActivationSuppressor(
        QObject *parent, QObject *originalAdaptor);

    QString category() const;
    QString id() const;
    QString title() const;
    QString status() const;
    int windowId() const;
    QString iconThemePath() const;
    QString iconName() const;
    SniPixmapList iconPixmap() const;
    QDBusObjectPath menu() const;
    bool itemIsMenu() const;
    QString overlayIconName() const;
    QString attentionIconName() const;
    QString attentionMovieName() const;

public slots:
    void ContextMenu(int x, int y);
    void SecondaryActivate(int x, int y);
    void Scroll(int delta, const QString &orientation);

signals:
    void NewTitle();
    void NewIcon();
    void NewAttentionIcon();
    void NewOverlayIcon();
    void NewMenu();
    void NewToolTip();
    void NewStatus(const QString &status);

private:
    QPointer<QObject> m_orig;
    mutable std::optional<SniPixmapList> m_cachedFallbackPixmaps;
};

bool installSniActivationSuppressor();

}  // namespace washi::sni

Q_DECLARE_METATYPE(washi::sni::SniPixmap)
Q_DECLARE_METATYPE(washi::sni::SniPixmapList)
