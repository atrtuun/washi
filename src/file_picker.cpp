#include "file_picker.h"

#include <QApplication>
#include <QByteArray>
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusObjectPath>
#include <QDBusVariant>
#include <QDir>
#include <QEventLoop>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QImageReader>
#include <QMetaObject>
#include <QPainter>
#include <QPointer>
#include <QSvgRenderer>
#include <QUrl>
#include <QUuid>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace washi::file_picker {

namespace {

inline constexpr const char *kImageNameFilter =
    "Images (*.png *.webp *.jpg *.jpeg *.svg);;All Files (*)";
inline constexpr const char *kPortalDest = "org.freedesktop.portal.Desktop";
inline constexpr const char *kPortalPath = "/org/freedesktop/portal/desktop";
inline constexpr const char *kPortalFileChooser = "org.freedesktop.portal.FileChooser";
inline constexpr const char *kPortalRequest = "org.freedesktop.portal.Request";

constexpr int kPreviewCanvasPx = 204;
constexpr int kPreviewArtPx = 192;
constexpr qint64 kMaxPreviewBytes = 20LL * 1024LL * 1024LL;

struct PortalFilterPattern {
    quint32 kind = 0;
    QString pattern;
};

struct PortalFilter {
    QString label;
    QList<PortalFilterPattern> patterns;
};

QDBusArgument &operator<<(QDBusArgument &arg, const PortalFilterPattern &p) {
    arg.beginStructure();
    arg << p.kind << p.pattern;
    arg.endStructure();
    return arg;
}

const QDBusArgument &operator>>(const QDBusArgument &arg, PortalFilterPattern &p) {
    arg.beginStructure();
    arg >> p.kind >> p.pattern;
    arg.endStructure();
    return arg;
}

QDBusArgument &operator<<(QDBusArgument &arg, const PortalFilter &f) {
    arg.beginStructure();
    arg << f.label << f.patterns;
    arg.endStructure();
    return arg;
}

const QDBusArgument &operator>>(const QDBusArgument &arg, PortalFilter &f) {
    arg.beginStructure();
    arg >> f.label >> f.patterns;
    arg.endStructure();
    return arg;
}

void registerPortalMetaTypes() {
    static bool registered = false;
    if (!registered) {
        registered = true;
        qDBusRegisterMetaType<PortalFilterPattern>();
        qDBusRegisterMetaType<QList<PortalFilterPattern>>();
        qDBusRegisterMetaType<PortalFilter>();
        qDBusRegisterMetaType<QList<PortalFilter>>();
    }
}

QString portalParentWindowId(QWidget *parent) {
    if (!parent || QApplication::platformName() != QLatin1String("xcb")) {
        return {};
    }
    const WId wid = parent->winId();
    return wid > 0 ? QStringLiteral("x11:%1").arg(static_cast<qulonglong>(wid), 0, 16)
                   : QString();
}

QString uriToLocalPath(const QString &uri) {
    if (uri.isEmpty()) {
        return {};
    }
    const QUrl url(uri);
    return url.isLocalFile() ? url.toLocalFile() : QString();
}

class PortalResponseReceiver : public QObject {
    Q_OBJECT
public:
    QString result;
    bool finished = false;
    QEventLoop *loop = nullptr;

public slots:
    void onResponse(uint responseCode, const QVariantMap &results) {
        if (responseCode == 0) {
            const QStringList uris = results.value(QStringLiteral("uris")).toStringList();
            if (!uris.isEmpty()) {
                result = uriToLocalPath(uris.first());
            }
        }
        finished = true;
        if (loop) {
            loop->quit();
        }
    }
};

std::optional<QString> pickImageViaPortal(
    QWidget *parent, const QString &title, const QString &startDir) {
    registerPortalMetaTypes();
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        return std::nullopt;
    }
    const QString uniqueName = bus.baseService();
    if (uniqueName.isEmpty()) {
        return std::nullopt;
    }

    QString sender = uniqueName;
    if (sender.startsWith(QLatin1Char(':'))) {
        sender.remove(0, 1);
    }
    sender.replace(QLatin1Char('.'), QLatin1Char('_'));

    const QString token =
        QStringLiteral("washi_%1").arg(QUuid::createUuid().toString(QUuid::Id128).left(12));
    const QString expectedPath =
        QStringLiteral("/org/freedesktop/portal/desktop/request/%1/%2").arg(sender, token);

    PortalResponseReceiver receiver;
    bus.connect(
        QLatin1String(kPortalDest),
        expectedPath,
        QLatin1String(kPortalRequest),
        QStringLiteral("Response"),
        &receiver,
        SLOT(onResponse(uint,QVariantMap)));

    const PortalFilter imageFilter{
        QStringLiteral("Images"),
        {
            {1u, QStringLiteral("image/png")},
            {1u, QStringLiteral("image/webp")},
            {1u, QStringLiteral("image/jpeg")},
            {1u, QStringLiteral("image/svg+xml")},
        },
    };
    const PortalFilter allFilter{
        QStringLiteral("All Files"),
        {{0u, QStringLiteral("*")}},
    };

    QVariantMap options;
    options.insert(QStringLiteral("handle_token"), token);
    options.insert(QStringLiteral("modal"), true);
    if (!startDir.isEmpty() && QFileInfo(startDir).isDir()) {
        QByteArray folderBytes = startDir.toUtf8();
        folderBytes.append('\0');
        options.insert(QStringLiteral("current_folder"), folderBytes);
    }
    options.insert(
        QStringLiteral("filters"),
        QVariant::fromValue(QList<PortalFilter>{imageFilter, allFilter}));
    options.insert(
        QStringLiteral("current_filter"), QVariant::fromValue(imageFilter));

    QDBusInterface iface(
        QLatin1String(kPortalDest),
        QLatin1String(kPortalPath),
        QLatin1String(kPortalFileChooser),
        bus);
    if (!iface.isValid()) {
        bus.disconnect(
            QLatin1String(kPortalDest),
            expectedPath,
            QLatin1String(kPortalRequest),
            QStringLiteral("Response"),
            &receiver,
            SLOT(onResponse(uint,QVariantMap)));
        return std::nullopt;
    }

    const QDBusMessage reply = iface.call(
        QStringLiteral("OpenFile"),
        portalParentWindowId(parent),
        title,
        options);
    if (reply.type() == QDBusMessage::ErrorMessage || reply.arguments().isEmpty()) {
        bus.disconnect(
            QLatin1String(kPortalDest),
            expectedPath,
            QLatin1String(kPortalRequest),
            QStringLiteral("Response"),
            &receiver,
            SLOT(onResponse(uint,QVariantMap)));
        return std::nullopt;
    }

    QString actualPath = expectedPath;
    if (reply.arguments().first().canConvert<QDBusObjectPath>()) {
        const QString p = reply.arguments().first().value<QDBusObjectPath>().path();
        if (!p.isEmpty()) {
            actualPath = p;
        }
    }
    if (actualPath != expectedPath) {
        bus.connect(
            QLatin1String(kPortalDest),
            actualPath,
            QLatin1String(kPortalRequest),
            QStringLiteral("Response"),
            &receiver,
            SLOT(onResponse(uint,QVariantMap)));
    }

    QEventLoop loop;
    receiver.loop = &loop;
    bool aborted = false;
    auto abortLoop = [&]() {
        aborted = true;
        loop.quit();
    };

    QPointer<QWidget> parentPtr(parent);
    const bool parentWasEnabled = parent ? parent->isEnabled() : false;
    QMetaObject::Connection quitConn;
    QMetaObject::Connection destroyConn;
    if (auto *app = QApplication::instance()) {
        quitConn = QObject::connect(app, &QCoreApplication::aboutToQuit, &loop, abortLoop);
    }
    if (parent) {
        destroyConn = QObject::connect(parent, &QObject::destroyed, &loop, abortLoop);
        parent->setEnabled(false);
    }

    if (!receiver.finished) {
        loop.exec();
    }

    QObject::disconnect(quitConn);
    QObject::disconnect(destroyConn);
    if (parentPtr && parentWasEnabled) {
        parentPtr->setEnabled(true);
    }

    bus.disconnect(
        QLatin1String(kPortalDest),
        expectedPath,
        QLatin1String(kPortalRequest),
        QStringLiteral("Response"),
        &receiver,
        SLOT(onResponse(uint,QVariantMap)));
    if (actualPath != expectedPath) {
        bus.disconnect(
            QLatin1String(kPortalDest),
            actualPath,
            QLatin1String(kPortalRequest),
            QStringLiteral("Response"),
            &receiver,
            SLOT(onResponse(uint,QVariantMap)));
    }

    if (!receiver.finished && aborted) {
        QDBusInterface reqIface(
            QLatin1String(kPortalDest), actualPath, QLatin1String(kPortalRequest), bus);
        reqIface.call(QDBus::NoBlock, QStringLiteral("Close"));
        return QString();
    }
    return receiver.result;
}

QString pickImageViaQtDialog(
    QWidget *parent, const QString &title, const QString &startDir) {
    ImagePreviewFileDialog dialog(parent, title, startDir);
    if (dialog.exec() == QDialog::Accepted) {
        const QStringList selected = dialog.selectedFiles();
        if (!selected.isEmpty()) {
            return selected.first();
        }
    }
    return {};
}

}  // namespace

QString formatFileSize(qint64 sizeBytes) {
    if (sizeBytes < 1024) {
        return QStringLiteral("%1 B").arg(sizeBytes);
    }
    if (sizeBytes < 1024LL * 1024LL) {
        return QStringLiteral("%1 KB").arg(sizeBytes / 1024.0, 0, 'f', 1);
    }
    return QStringLiteral("%1 MB").arg(sizeBytes / (1024.0 * 1024.0), 0, 'f', 1);
}

std::pair<QPixmap, QString> loadPreviewPixmap(const QString &path, int maxPx, double dpr) {
    const QFileInfo fi(path);
    if (path.isEmpty() || !fi.exists() || !fi.isFile()) {
        return {{}, QStringLiteral("Select an image to preview")};
    }

    const QString name = fi.fileName();
    const qint64 sizeBytes = fi.size();
    if (sizeBytes > kMaxPreviewBytes) {
        return {{}, QStringLiteral("%1\nFile too large to preview").arg(name)};
    }

    const double scale = std::max(1.0, dpr);
    const int targetPx = std::max(1, static_cast<int>(std::llround(maxPx * scale)));
    const QString sizeStr = formatFileSize(sizeBytes);

    if (path.toLower().endsWith(QLatin1String(".svg"))) {
        QSvgRenderer renderer(path);
        if (!renderer.isValid()) {
            return {{}, QStringLiteral("Unable to preview file")};
        }
        const QSize defSz = renderer.defaultSize();
        QSize renderSz;
        QString meta;
        if (!defSz.isEmpty() && defSz.width() > 0 && defSz.height() > 0) {
            renderSz = defSz.scaled(targetPx, targetPx, Qt::KeepAspectRatio);
            meta = QStringLiteral("%1\n%2 × %3 px · %4")
                       .arg(name)
                       .arg(defSz.width())
                       .arg(defSz.height())
                       .arg(sizeStr);
        } else {
            renderSz = QSize(targetPx, targetPx);
            meta = QStringLiteral("%1\nSVG · %2").arg(name, sizeStr);
        }
        QPixmap pm(std::max(1, renderSz.width()), std::max(1, renderSz.height()));
        pm.fill(Qt::transparent);
        QPainter painter(&pm);
        painter.setRenderHint(QPainter::Antialiasing);
        renderer.render(&painter);
        painter.end();
        pm.setDevicePixelRatio(scale);
        return {pm, meta};
    }

    QImageReader reader(path);
    reader.setAutoTransform(true);
    const QSize origSize = reader.size();
    if (origSize.isValid() && !origSize.isEmpty()) {
        reader.setScaledSize(origSize.scaled(targetPx, targetPx, Qt::KeepAspectRatio));
    }
    const QImage image = reader.read();
    if (image.isNull()) {
        return {{}, QStringLiteral("Unable to preview file")};
    }

    QPixmap pm = QPixmap::fromImage(image);
    pm.setDevicePixelRatio(scale);
    const QString dims = (origSize.isValid() && !origSize.isEmpty())
                             ? QStringLiteral("%1 × %2 px").arg(origSize.width()).arg(origSize.height())
                             : QStringLiteral("%1 × %2 px").arg(image.width()).arg(image.height());
    return {pm, QStringLiteral("%1\n%2 · %3").arg(name, dims, sizeStr)};
}

ImagePreviewFileDialog::ImagePreviewFileDialog(
    QWidget *parent, const QString &title, const QString &startDir)
    : QFileDialog(parent, title, startDir, QLatin1String(kImageNameFilter)) {
    setOption(QFileDialog::DontUseNativeDialog, true);
    setFileMode(QFileDialog::ExistingFile);
    setAcceptMode(QFileDialog::AcceptOpen);
    resize(820, 480);

    m_previewPane = new QFrame(this);
    m_previewPane->setObjectName(QStringLiteral("imagePreviewPane"));
    m_previewPane->setFixedWidth(230);
    m_previewPane->setStyleSheet(
        QStringLiteral("QFrame#imagePreviewPane { background: transparent; padding-left: 8px; }"));

    auto *paneLayout = new QVBoxLayout(m_previewPane);
    paneLayout->setContentsMargins(6, 6, 4, 6);
    paneLayout->setSpacing(8);

    auto *titleLbl = new QLabel(QStringLiteral("Preview"), m_previewPane);
    titleLbl->setObjectName(QStringLiteral("imagePreviewTitle"));
    titleLbl->setAlignment(Qt::AlignCenter);
    titleLbl->setStyleSheet(QStringLiteral(
        "QLabel#imagePreviewTitle { "
        "color: #b5b5b5; font-size: 9pt; font-weight: 600; background: transparent; "
        "}"));
    paneLayout->addWidget(titleLbl);

    m_previewCanvas = new QLabel(QStringLiteral("No image"), m_previewPane);
    m_previewCanvas->setObjectName(QStringLiteral("imagePreviewCanvas"));
    m_previewCanvas->setFixedSize(kPreviewCanvasPx, kPreviewCanvasPx);
    m_previewCanvas->setAlignment(Qt::AlignCenter);
    m_previewCanvas->setStyleSheet(QStringLiteral(
        "QLabel#imagePreviewCanvas { "
        "background-color: #262626; border: 1px solid #3c3c3c; "
        "border-radius: 8px; color: #8c8c8c; padding: 4px; "
        "}"));
    paneLayout->addWidget(m_previewCanvas, 0, Qt::AlignHCenter);

    m_previewMeta = new QLabel(QStringLiteral("Select an image to preview"), m_previewPane);
    m_previewMeta->setObjectName(QStringLiteral("imagePreviewMeta"));
    m_previewMeta->setAlignment(Qt::AlignHCenter | Qt::AlignTop);
    m_previewMeta->setWordWrap(true);
    m_previewMeta->setStyleSheet(QStringLiteral(
        "QLabel#imagePreviewMeta { "
        "color: #a8a8a8; font-size: 8.5pt; background: transparent; "
        "}"));
    paneLayout->addWidget(m_previewMeta);
    paneLayout->addStretch(1);

    if (auto *grid = qobject_cast<QGridLayout *>(layout())) {
        const int col = grid->columnCount();
        const int rowSpan = std::max(1, grid->rowCount());
        grid->addWidget(m_previewPane, 0, col, rowSpan, 1);
    }

    connect(this, &QFileDialog::currentChanged, this, &ImagePreviewFileDialog::updatePreview);
}

void ImagePreviewFileDialog::updatePreview(const QString &path) {
    const auto [pixmap, meta] = loadPreviewPixmap(path, kPreviewArtPx, devicePixelRatioF());
    if (pixmap.isNull()) {
        m_previewCanvas->clear();
        m_previewCanvas->setText(QStringLiteral("No image"));
    } else {
        m_previewCanvas->setPixmap(pixmap);
    }
    m_previewMeta->setText(meta);
}

QString chooseImageFile(QWidget *parent, const QString &title, const QString &startDir) {
    const QString resolvedDir = startDir.isEmpty() ? QDir::homePath() : startDir;
    const QString platform = QApplication::platformName();
    if (platform != QLatin1String("offscreen") && platform != QLatin1String("minimal")) {
        if (const auto portalRes = pickImageViaPortal(parent, title, resolvedDir)) {
            return *portalRes;
        }
    }
    return pickImageViaQtDialog(parent, title, resolvedDir);
}

}  // namespace washi::file_picker

#include "file_picker.moc"
