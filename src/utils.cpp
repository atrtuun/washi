#include "utils.h"

#include "autostart.h"
#include "qt_compat.h"

#include <QColor>
#include <QCoreApplication>
#include <QDataStream>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHash>
#include <QIconEngine>
#include <QIODevice>
#include <QImage>
#include <QObject>
#include <QPaintDevice>
#include <QPainter>
#include <QRectF>
#include <QRegularExpression>
#include <QSvgRenderer>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <vector>

namespace washi::utils {

namespace {

constexpr quint32 kSaveGeometryMagic = 0x1D9D0CBu;

struct CacheStore {
    bool postRoutineRegistered = false;
    std::mutex mutex;
    QHash<QString, QIcon> assetFileIconCache;
    QHash<QString, QIcon> trayIconCache;
    QHash<QString, QImage> scaledAssetImageCache;
    QHash<QString, QByteArray> svgSources;
    QHash<QString, QPixmap> svgPixmapCache;
    QHash<QString, QIcon> svgIconCache;
    QHash<QString, QPixmap> brandPixmapCache;
    QHash<QString, QPixmap> appIconPixmapCache;
};

CacheStore &cacheStore() {
    static CacheStore store;
    return store;
}

void cleanupPixmapCaches() {
    auto &s = cacheStore();
    std::lock_guard<std::mutex> lock(s.mutex);
    s.assetFileIconCache.clear();
    s.trayIconCache.clear();
    s.svgPixmapCache.clear();
    s.svgIconCache.clear();
    s.brandPixmapCache.clear();
    s.appIconPixmapCache.clear();
    s.postRoutineRegistered = false;
}

void ensureCleanupRegistered(CacheStore &s) {
    if (!s.postRoutineRegistered) {
        if (auto *app = QCoreApplication::instance()) {
            s.postRoutineRegistered = true;
            QObject::connect(app, &QCoreApplication::aboutToQuit, cleanupPixmapCaches);
        }
    }
}

QIcon cachedAssetFileIcon(const QString &filename) {
    auto &s = cacheStore();
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        auto it = s.assetFileIconCache.constFind(filename);
        if (it != s.assetFileIconCache.constEnd()) {
            return it.value();
        }
    }
    const QString path = QStringLiteral(":/washi/assets/%1").arg(filename);
    if (!QFile::exists(path)) {
        return {};
    }
    QIcon icon(path);
    if (icon.isNull()) {
        return {};
    }
    std::lock_guard<std::mutex> lock(s.mutex);
    ensureCleanupRegistered(s);
    s.assetFileIconCache.insert(filename, icon);
    return icon;
}

double normalizeIconDpr(double dpr) {
    double effective = dpr;
    if (!(effective > 0.0) || !std::isfinite(effective)) {
        effective = qGuiApp ? static_cast<double>(qGuiApp->devicePixelRatio()) : 1.0;
    }
    const double clamped = std::clamp(effective, 1.0, 4.0);
    return std::round(clamped * 1000.0) / 1000.0;
}

constexpr double kLanczosPi = 3.14159265358979323846;
constexpr int kLanczosShift = 14;
constexpr int kLanczosOne = 1 << kLanczosShift;
constexpr int kLanczosHalf = 1 << (kLanczosShift - 1);

double lanczos3Weight(double x) {
    x = std::abs(x);
    if (x < 1e-7) {
        return 1.0;
    }
    if (x >= 3.0) {
        return 0.0;
    }
    const double px = kLanczosPi * x;
    return (std::sin(px) / px) * (std::sin(px / 3.0) / (px / 3.0));
}

struct LanczosAxisTaps {
    std::vector<int> start;
    std::vector<int> count;
    std::vector<int> offset;
    std::vector<int32_t> weights;
};

LanczosAxisTaps buildLanczos3AxisTaps(int srcLen, int dstLen) {
    LanczosAxisTaps taps;
    if (srcLen <= 0 || dstLen <= 0) {
        return taps;
    }
    const auto uDstLen = static_cast<std::size_t>(dstLen);
    taps.start.resize(uDstLen);
    taps.count.resize(uDstLen);
    taps.offset.resize(uDstLen);

    const double ratio = static_cast<double>(srcLen) / static_cast<double>(dstLen);
    const double scale = std::max(1.0, ratio);
    const double support = 3.0 * scale;
    const std::size_t estPerTap = static_cast<std::size_t>(std::ceil(support * 2.0)) + 2ULL;
    taps.weights.reserve(uDstLen * estPerTap);

    std::vector<double> rawWeights;
    for (int d = 0; d < dstLen; ++d) {
        const auto ud = static_cast<std::size_t>(d);
        const double center = (static_cast<double>(d) + 0.5) * ratio - 0.5;
        const int left = std::max(0, static_cast<int>(std::floor(center - support)));
        const int right = std::min(srcLen - 1, static_cast<int>(std::ceil(center + support)));
        const int cnt = std::max(1, right - left + 1);
        taps.start[ud] = left;
        taps.count[ud] = cnt;
        taps.offset[ud] = static_cast<int>(taps.weights.size());

        rawWeights.resize(static_cast<std::size_t>(cnt));
        double sum = 0.0;
        for (int i = 0; i < cnt; ++i) {
            const double w = lanczos3Weight((static_cast<double>(left + i) - center) / scale);
            rawWeights[static_cast<std::size_t>(i)] = w;
            sum += w;
        }
        const double invSum = (std::abs(sum) > 1e-8) ? (1.0 / sum) : 1.0;

        int32_t intSum = 0;
        int maxIdx = 0;
        int32_t maxAbs = -1;
        for (int i = 0; i < cnt; ++i) {
            const int32_t q = static_cast<int32_t>(
                std::llround(rawWeights[static_cast<std::size_t>(i)] * invSum * kLanczosOne));
            taps.weights.push_back(q);
            intSum += q;
            if (std::abs(q) > maxAbs) {
                maxAbs = std::abs(q);
                maxIdx = i;
            }
        }
        taps.weights[static_cast<std::size_t>(taps.offset[ud] + maxIdx)] +=
            (kLanczosOne - intSum);
    }
    return taps;
}

QImage downscaleMonochromeAlphaLanczos3(
    const QImage &srcIn,
    int dstW,
    int dstH,
    const QColor &tint,
    double opacity) {
    if (srcIn.isNull() || dstW <= 0 || dstH <= 0) {
        return {};
    }
    const QImage src = (srcIn.format() == QImage::Format_ARGB32_Premultiplied)
                           ? srcIn
                           : srcIn.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    const int srcW = src.width();
    const int srcH = src.height();
    const LanczosAxisTaps hx = buildLanczos3AxisTaps(srcW, dstW);
    const LanczosAxisTaps hy = buildLanczos3AxisTaps(srcH, dstH);

    const auto uDstW = static_cast<std::size_t>(dstW);
    std::vector<int16_t> tmp(static_cast<std::size_t>(srcH) * uDstW);
    for (int y = 0; y < srcH; ++y) {
        const auto *row = reinterpret_cast<const QRgb *>(src.constScanLine(y));
        int16_t *outRow = tmp.data() + static_cast<std::size_t>(y) * uDstW;
        for (int x = 0; x < dstW; ++x) {
            const auto ux = static_cast<std::size_t>(x);
            const int s0 = hx.start[ux];
            const int cnt = hx.count[ux];
            const int32_t *w = hx.weights.data() + hx.offset[ux];
            int32_t acc = kLanczosHalf;
            for (int i = 0; i < cnt; ++i) {
                acc += w[i] * static_cast<int32_t>(qAlpha(row[s0 + i]));
            }
            outRow[x] = static_cast<int16_t>(acc >> kLanczosShift);
        }
    }

    const double effOpacity = std::clamp(opacity, 0.0, 1.0);
    const int r = tint.red();
    const int g = tint.green();
    const int b = tint.blue();
    const int alphaScale = static_cast<int>(std::llround(effOpacity * 255.0));

    QImage dst(dstW, dstH, QImage::Format_ARGB32_Premultiplied);
    std::vector<int32_t> acc(uDstW);
    for (int y = 0; y < dstH; ++y) {
        std::fill(acc.begin(), acc.end(), kLanczosHalf);
        const auto uy = static_cast<std::size_t>(y);
        const int s0 = hy.start[uy];
        const int cnt = hy.count[uy];
        const int32_t *w = hy.weights.data() + hy.offset[uy];
        for (int i = 0; i < cnt; ++i) {
            const int32_t wi = w[i];
            const int16_t *inRow = tmp.data() + static_cast<std::size_t>(s0 + i) * uDstW;
            for (int x = 0; x < dstW; ++x) {
                acc[static_cast<std::size_t>(x)] += wi * inRow[x];
            }
        }
        auto *outRow = reinterpret_cast<QRgb *>(dst.scanLine(y));
        for (int x = 0; x < dstW; ++x) {
            const int rawA =
                std::clamp(acc[static_cast<std::size_t>(x)] >> kLanczosShift, 0, 255);
            const int outA = (rawA * alphaScale + 127) / 255;
            if (outA <= 0) {
                outRow[x] = 0;
            } else {
                outRow[x] = qRgba(
                    (r * outA + 127) / 255,
                    (g * outA + 127) / 255,
                    (b * outA + 127) / 255,
                    outA);
            }
        }
    }
    return dst;
}

QPixmap renderSvgPixmapAtPhysicalSize(
    const QString &name,
    const QString &color,
    int physPx,
    double dprKey,
    bool filled = false,
    double strokeWidth = 0.0,
    double opacity = 1.0) {
    const int targetPhys = std::max(1, physPx);
    const QString key = QStringLiteral("%1|%2|%3|%4|%5|%6|%7")
                            .arg(name, color)
                            .arg(targetPhys)
                            .arg(dprKey, 0, 'f', 3)
                            .arg(filled ? 1 : 0)
                            .arg(strokeWidth, 0, 'f', 2)
                            .arg(opacity, 0, 'f', 2);
    auto &s = cacheStore();
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        auto it = s.svgPixmapCache.constFind(key);
        if (it != s.svgPixmapCache.constEnd()) {
            return it.value();
        }
    }

    QByteArray source;
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        auto sit = s.svgSources.constFind(name);
        if (sit != s.svgSources.constEnd()) {
            source = sit.value();
        }
    }
    if (source.isEmpty()) {
        QFile f(QStringLiteral(":/washi/assets/icons/%1.svg").arg(name));
        if (f.open(QIODevice::ReadOnly)) {
            source = f.readAll();
            std::lock_guard<std::mutex> lock(s.mutex);
            s.svgSources.insert(name, source);
        }
    }
    if (source.isEmpty()) {
        return {};
    }

    QByteArray svg = source;
    svg.replace("currentColor", color.toUtf8());
    if (strokeWidth > 0.0) {
        svg.replace(
            "stroke-width=\"2\"",
            QByteArray("stroke-width=\"") + QByteArray::number(strokeWidth, 'f', 2) + "\"");
    }
    if (filled) {
        const int idx = svg.indexOf("fill=\"none\"");
        if (idx >= 0) {
            svg.replace(idx, 11, QByteArray("fill=\"") + color.toUtf8() + "\"");
        }
    }

    QSvgRenderer renderer(svg);
    if (!renderer.isValid()) {
        return {};
    }

    const bool supersample = (targetPhys < 48);
    const int ss = !supersample
                       ? 1
                       : (targetPhys <= 24 ? std::max(4, (64 + targetPhys - 1) / targetPhys) : 2);
    const int renderPx = targetPhys * ss;
    const QColor tint(color);
    const bool monochromeTint = supersample && tint.isValid();

    // Qt's 26.6 fixed-point stroker drops Tabler's 0.01-unit dot paths below ~19 px,
    // and direct sub-20 px vector rasterization half-pixel-blurs 24x24 grid strokes.
    // Supersample onto a high-resolution grid and downscale with Lanczos-3.
    QImage canvas(renderPx, renderPx, QImage::Format_ARGB32_Premultiplied);
    canvas.fill(Qt::transparent);
    {
        QPainter painter(&canvas);
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
        if (!monochromeTint && opacity < 0.999) {
            painter.setOpacity(std::max(0.0, opacity));
        }
        renderer.render(
            &painter,
            QRectF(0.0, 0.0, static_cast<double>(renderPx), static_cast<double>(renderPx)));
    }
    if (supersample) {
        canvas = monochromeTint
                     ? downscaleMonochromeAlphaLanczos3(
                           canvas, targetPhys, targetPhys, tint, opacity)
                     : downscaleImageLanczos3(canvas, QSize(targetPhys, targetPhys));
    }
    QPixmap pixmap = QPixmap::fromImage(canvas);
    pixmap.setDevicePixelRatio(dprKey);

    std::lock_guard<std::mutex> lock(s.mutex);
    ensureCleanupRegistered(s);
    s.svgPixmapCache.insert(key, pixmap);
    return pixmap;
}

class SvgIconEngine final : public QIconEngine {
public:
    SvgIconEngine(
        QString name,
        QString color,
        int defaultSize,
        bool filled,
        QString activeColor,
        QString hoverColor,
        bool activeFilled,
        QString themeIconName = {})
        : m_name(std::move(name)),
          m_color(std::move(color)),
          m_defaultSize(std::max(1, defaultSize)),
          m_filled(filled),
          m_activeColor(std::move(activeColor)),
          m_hoverColor(std::move(hoverColor)),
          m_activeFilled(activeFilled),
          m_themeIconName(std::move(themeIconName)) {}

    void paint(
        QPainter *painter,
        const QRect &rect,
        QIcon::Mode mode,
        QIcon::State state) override {
        if (!painter || rect.isEmpty() || m_name.isEmpty()) {
            return;
        }
        const double rawDpr =
            painter->device() ? painter->device()->devicePixelRatioF() : 1.0;
        const double dprKey = normalizeIconDpr(rawDpr);
        const int logicalPx = std::max(1, std::min(rect.width(), rect.height()));
        const int physPx = std::max(1, static_cast<int>(std::llround(logicalPx * dprKey)));
        const Variant v = resolveVariant(mode, state);
        const QPixmap pm = renderSvgPixmapAtPhysicalSize(
            m_name, v.color, physPx, dprKey, v.filled, 0.0, v.opacity);
        if (pm.isNull()) {
            return;
        }
        const QSizeF dipSz = pm.deviceIndependentSize();
        const QPointF topLeft(
            std::round((rect.x() + (rect.width() - dipSz.width()) * 0.5) * dprKey) / dprKey,
            std::round((rect.y() + (rect.height() - dipSz.height()) * 0.5) * dprKey) / dprKey);
        painter->save();
        painter->setRenderHint(QPainter::SmoothPixmapTransform, true);
        painter->drawPixmap(topLeft, pm);
        painter->restore();
    }

    QSize actualSize(const QSize &size, QIcon::Mode mode, QIcon::State state) override {
        Q_UNUSED(mode);
        Q_UNUSED(state);
        return (size.isValid() && !size.isEmpty()) ? size : QSize(m_defaultSize, m_defaultSize);
    }

    QList<QSize> availableSizes(QIcon::Mode mode, QIcon::State state) override {
        Q_UNUSED(mode);
        Q_UNUSED(state);
        return {QSize(m_defaultSize, m_defaultSize)};
    }

    QString iconName() override { return m_themeIconName; }

    bool isNull() override { return m_name.isEmpty(); }

    QIconEngine *clone() const override { return new SvgIconEngine(*this); }

    QPixmap pixmap(const QSize &size, QIcon::Mode mode, QIcon::State state) override {
        const QSize req =
            (size.isValid() && !size.isEmpty()) ? size : QSize(m_defaultSize, m_defaultSize);
        const int px = std::max(1, std::min(req.width(), req.height()));
        const Variant v = resolveVariant(mode, state);
        return renderSvgPixmapAtPhysicalSize(
            m_name, v.color, px, 1.0, v.filled, 0.0, v.opacity);
    }

    QPixmap scaledPixmap(
        const QSize &size,
        QIcon::Mode mode,
        QIcon::State state,
        qreal scale) override {
        const double dprKey = normalizeIconDpr(scale);
        const QSize req =
            (size.isValid() && !size.isEmpty()) ? size : QSize(m_defaultSize, m_defaultSize);
        const QSize physSz = compat::iconEnginePhysicalSize(req, dprKey);
        const int physPx = std::max(1, std::min(physSz.width(), physSz.height()));
        const Variant v = resolveVariant(mode, state);
        return renderSvgPixmapAtPhysicalSize(
            m_name, v.color, physPx, dprKey, v.filled, 0.0, v.opacity);
    }

private:
    struct Variant {
        QString color;
        bool filled;
        double opacity;
    };

    Variant resolveVariant(QIcon::Mode mode, QIcon::State state) const {
        QString col = m_color;
        bool filled = m_filled;
        if (state == QIcon::On && !m_activeColor.isEmpty()) {
            col = m_activeColor;
            filled = m_activeFilled || m_filled;
        } else if (mode == QIcon::Active && !m_hoverColor.isEmpty()) {
            col = m_hoverColor;
        }
        const double opacity = (mode == QIcon::Disabled) ? 0.40 : 1.0;
        return Variant{std::move(col), filled, opacity};
    }

    QString m_name;
    QString m_color;
    int m_defaultSize = 24;
    bool m_filled = false;
    QString m_activeColor;
    QString m_hoverColor;
    bool m_activeFilled = false;
    QString m_themeIconName;
};

QIcon svgIcon(
    const QString &name,
    const QString &color,
    int size,
    const QString &activeColor = {},
    const QString &hoverColor = {},
    bool filled = false,
    bool activeFilled = false,
    const QString &themeIconName = {}) {
    const QString active = (!activeColor.isEmpty() && activeColor != color) ? activeColor : QString();
    const QString hover = (!hoverColor.isEmpty() && hoverColor != color && active.isEmpty())
                              ? hoverColor
                              : QString();
    const bool effActiveFilled = !active.isEmpty() && (activeFilled || filled);
    const QString key = QStringLiteral("%1|%2|%3|%4|%5|%6|%7|%8")
                            .arg(name, color)
                            .arg(size)
                            .arg(filled ? 1 : 0)
                            .arg(effActiveFilled ? 1 : 0)
                            .arg(active, hover, themeIconName);
    auto &s = cacheStore();
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        auto it = s.svgIconCache.constFind(key);
        if (it != s.svgIconCache.constEnd()) {
            return it.value();
        }
    }

    QIcon icon(new SvgIconEngine(
        name, color, size, filled, active, hover, effActiveFilled, themeIconName));

    std::lock_guard<std::mutex> lock(s.mutex);
    ensureCleanupRegistered(s);
    s.svgIconCache.insert(key, icon);
    return icon;
}

QImage scaledAssetImage(const QString &filename, int physPx) {
    const int target = std::max(1, physPx);
    const QString key = QStringLiteral("%1|%2").arg(filename).arg(target);
    auto &s = cacheStore();
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        auto it = s.scaledAssetImageCache.constFind(key);
        if (it != s.scaledAssetImageCache.constEnd()) {
            return it.value();
        }
    }

    const QString path = QStringLiteral(":/washi/assets/%1").arg(filename);
    QImage image(path);
    QImage scaled;
    if (!image.isNull()) {
        const QSize targetSz = image.size().scaled(target, target, Qt::KeepAspectRatio);
        scaled = downscaleImageLanczos3(image, targetSz);
    }

    std::lock_guard<std::mutex> lock(s.mutex);
    s.scaledAssetImageCache.insert(key, scaled);
    return scaled;
}

// TrayIconEngine exposes the symbolic XDG iconName() for SNI panels that
// recolor monochrome icons while rendering full-color app_icon.png pixmaps
// as an automatic fallback for XEmbed trays and non-themed SNI hosts.
class TrayIconEngine final : public QIconEngine {
public:
    explicit TrayIconEngine(QString themeIconName)
        : m_themeIconName(std::move(themeIconName)) {}

    void paint(
        QPainter *painter,
        const QRect &rect,
        QIcon::Mode mode,
        QIcon::State state) override {
        Q_UNUSED(state);
        if (!painter || rect.isEmpty()) {
            return;
        }
        const double rawDpr =
            painter->device() ? painter->device()->devicePixelRatioF() : 1.0;
        const double dprKey = normalizeIconDpr(rawDpr);
        const int logicalPx = std::max(1, std::min(rect.width(), rect.height()));
        const QPixmap pm = appIconPixmap(logicalPx, dprKey);
        if (pm.isNull()) {
            return;
        }
        const QSizeF dipSz = pm.deviceIndependentSize();
        const QPointF topLeft(
            std::round((rect.x() + (rect.width() - dipSz.width()) * 0.5) * dprKey) / dprKey,
            std::round((rect.y() + (rect.height() - dipSz.height()) * 0.5) * dprKey) / dprKey);
        painter->save();
        painter->setRenderHint(QPainter::SmoothPixmapTransform, true);
        if (mode == QIcon::Disabled) {
            painter->setOpacity(0.40);
        }
        painter->drawPixmap(topLeft, pm);
        painter->restore();
    }

    QSize actualSize(const QSize &size, QIcon::Mode mode, QIcon::State state) override {
        Q_UNUSED(mode);
        Q_UNUSED(state);
        return (size.isValid() && !size.isEmpty()) ? size : QSize(24, 24);
    }

    QList<QSize> availableSizes(QIcon::Mode mode, QIcon::State state) override {
        Q_UNUSED(mode);
        Q_UNUSED(state);
        return {
            QSize(16, 16),
            QSize(22, 22),
            QSize(24, 24),
            QSize(32, 32),
            QSize(48, 48),
        };
    }

    QString iconName() override { return m_themeIconName; }

    bool isNull() override {
        return !QFile::exists(QStringLiteral(":/washi/assets/app_icon.png"));
    }

    QIconEngine *clone() const override { return new TrayIconEngine(*this); }

    QPixmap pixmap(const QSize &size, QIcon::Mode mode, QIcon::State state) override {
        return scaledPixmap(size, mode, state, 1.0);
    }

    QPixmap scaledPixmap(
        const QSize &size,
        QIcon::Mode mode,
        QIcon::State state,
        qreal scale) override {
        Q_UNUSED(state);
        const double dprKey = normalizeIconDpr(scale);
        const QSize req = (size.isValid() && !size.isEmpty()) ? size : QSize(24, 24);
        const QSize physSz = compat::iconEnginePhysicalSize(req, dprKey);
        const int physPx = std::max(1, std::min(physSz.width(), physSz.height()));
        const QImage scaled = scaledAssetImage(QStringLiteral("app_icon.png"), physPx);
        if (scaled.isNull()) {
            return {};
        }
        QPixmap pm = QPixmap::fromImage(scaled);
        if (mode == QIcon::Disabled) {
            QPixmap faded(pm.size());
            faded.fill(Qt::transparent);
            QPainter p(&faded);
            p.setOpacity(0.40);
            p.drawPixmap(0, 0, pm);
            p.end();
            pm = faded;
        }
        pm.setDevicePixelRatio(dprKey);
        return pm;
    }

private:
    QString m_themeIconName;
};

QPixmap tintPixmap(const QPixmap &pixmap, const QString &color) {
    QPixmap tinted(pixmap.size());
    tinted.fill(Qt::transparent);
    QPainter painter(&tinted);
    painter.drawPixmap(0, 0, pixmap);
    painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
    painter.fillRect(tinted.rect(), QColor(color));
    painter.end();
    return tinted;
}

QRect screenBounds(const QScreen *screen) {
    if (!screen) {
        return {};
    }
    const QRect g = screen->geometry();
    if (g.isValid() && !g.isEmpty()) {
        return g;
    }
    const QRect a = screen->availableGeometry();
    if (a.isValid() && !a.isEmpty()) {
        return a;
    }
    return {};
}

}  // namespace

bool hasInstalledSymbolicTrayIcon(const QStringList &xdgDataDirs) {
    QStringList dirs = xdgDataDirs;
    if (dirs.isEmpty()) {
        QString dataHome = qEnvironmentVariable("XDG_DATA_HOME");
        if (dataHome.isEmpty()) {
            dataHome = QDir::homePath() + QStringLiteral("/.local/share");
        }
        if (!dataHome.isEmpty()) {
            dirs.append(dataHome);
        }
        QString dataDirs = qEnvironmentVariable("XDG_DATA_DIRS");
        if (dataDirs.isEmpty()) {
            dataDirs = QStringLiteral("/usr/local/share:/usr/share");
        }
        dirs.append(dataDirs.split(QLatin1Char(':'), Qt::SkipEmptyParts));
    }

    const QString relPath = QStringLiteral("icons/hicolor/scalable/apps/%1.svg")
                                .arg(QLatin1String(config::kTraySymbolicIconName));
    for (const QString &dir : dirs) {
        if (dir.isEmpty()) {
            continue;
        }
        if (QFileInfo::exists(QDir(dir).filePath(relPath))) {
            return true;
        }
    }
    return false;
}

QIcon createTrayIcon() {
    QString themeName = QString::fromLatin1(config::kTraySymbolicIconName);
    const QString platformTheme = qEnvironmentVariable("QT_QPA_PLATFORMTHEME");
    if (platformTheme.contains(QLatin1String("kde"), Qt::CaseInsensitive) &&
        !autostart::isFlatpakRuntime() &&
        !hasInstalledSymbolicTrayIcon()) {
        // Under KDE's platform theme without the symbolic SVG in host hicolor,
        // clearing iconName() triggers KDEPlatformSystemTrayIcon's pixmap path
        // so full-color app_icon.png renders instead of a missing icon.
        themeName.clear();
    }

    auto &s = cacheStore();
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        auto it = s.trayIconCache.constFind(themeName);
        if (it != s.trayIconCache.constEnd()) {
            return it.value();
        }
    }

    if (QFile::exists(QStringLiteral(":/washi/assets/app_icon.png"))) {
        QIcon icon(new TrayIconEngine(themeName));
        std::lock_guard<std::mutex> lock(s.mutex);
        ensureCleanupRegistered(s);
        s.trayIconCache.insert(themeName, icon);
        return icon;
    }

    QIcon fast = cachedAssetFileIcon(QStringLiteral("tray_icon.png"));
    if (!fast.isNull()) {
        return fast;
    }
    QPixmap pm(32, 32);
    pm.fill(QColor(getTheme(QString::fromLatin1(config::kDefaultTheme)).bg));
    return QIcon(pm);
}

QIcon createAppIcon() {
    QIcon fast = cachedAssetFileIcon(QStringLiteral("app_icon.png"));
    if (!fast.isNull()) {
        return fast;
    }
    QPixmap pm(32, 32);
    pm.fill(QColor(getTheme(QString::fromLatin1(config::kDefaultTheme)).bg));
    return QIcon(pm);
}

QIcon createTrayMenuIcon(
    const QString &tablerName,
    const QString &themeIconName,
    const QString &color,
    int size) {
    return svgIcon(tablerName, color, size, {}, {}, false, false, themeIconName);
}

QPixmap svgPixmap(
    const QString &name,
    const QString &color,
    int size,
    bool filled,
    double strokeWidth,
    double dpr) {
    const double dprKey = normalizeIconDpr(dpr);
    const int physPx = std::max(1, static_cast<int>(std::llround(size * dprKey)));
    return renderSvgPixmapAtPhysicalSize(name, color, physPx, dprKey, filled, strokeWidth);
}

QPixmap iconPixmap(
    const QString &name,
    const QString &color,
    int size,
    double strokeWidth,
    double dpr) {
    return svgPixmap(name, color, size, false, strokeWidth, dpr);
}

QIcon createBoldIcon(const QString &color, int size, const QString &activeColor) {
    return svgIcon(QStringLiteral("bold"), color, size, activeColor);
}
QIcon createItalicIcon(const QString &color, int size, const QString &activeColor) {
    return svgIcon(QStringLiteral("italic"), color, size, activeColor);
}
QIcon createUnderlineIcon(const QString &color, int size, const QString &activeColor) {
    return svgIcon(QStringLiteral("underline"), color, size, activeColor);
}
QIcon createStrikeIcon(const QString &color, int size, const QString &activeColor) {
    return svgIcon(QStringLiteral("strikethrough"), color, size, activeColor);
}
QIcon createBulletListIcon(const QString &color, int size, const QString &activeColor) {
    return svgIcon(QStringLiteral("list"), color, size, activeColor);
}
QIcon createNumberedListIcon(const QString &color, int size, const QString &activeColor) {
    return svgIcon(QStringLiteral("list-numbers"), color, size, activeColor);
}
QIcon createChecklistIcon(const QString &color, int size, const QString &activeColor) {
    return svgIcon(QStringLiteral("list-check"), color, size, activeColor);
}

QIcon createPinIcon(const QString &color, int size, bool filled, const QString &activeColor) {
    if (!activeColor.isEmpty() && activeColor != color) {
        return svgIcon(QStringLiteral("pin"), color, size, activeColor, {}, false, true);
    }
    return svgIcon(QStringLiteral("pin"), color, size, {}, {}, filled);
}

QIcon createPlusIcon(const QString &color, int size) {
    return svgIcon(QStringLiteral("plus"), color, size);
}
QIcon createOptionsIcon(const QString &color, int size) {
    return svgIcon(QStringLiteral("dots"), color, size);
}
QIcon createCollapseIcon(const QString &color, int size) {
    return svgIcon(QStringLiteral("minimize"), color, size);
}
QIcon createExpandIcon(const QString &color, int size) {
    return svgIcon(QStringLiteral("maximize"), color, size);
}
QIcon createCloseIcon(const QString &color, int size) {
    return svgIcon(QStringLiteral("x"), color, size);
}
QIcon createNotesListIcon(const QString &color, int size) {
    return svgIcon(QStringLiteral("align-left"), color, size);
}
QIcon createTrashIcon(const QString &color, int size, const QString &hoverColor) {
    return svgIcon(QStringLiteral("trash"), color, size, {}, hoverColor);
}
QIcon createImageIcon(const QString &color, int size, const QString &hoverColor) {
    return svgIcon(QStringLiteral("photo"), color, size, {}, hoverColor);
}
QIcon createCheckIcon(const QString &color, int size) {
    return svgIcon(QStringLiteral("check"), color, size);
}
QIcon createSearchIcon(const QString &color, int size) {
    return svgIcon(QStringLiteral("search"), color, size);
}
QIcon createGearIcon(const QString &color, int size) {
    return svgIcon(QStringLiteral("settings"), color, size);
}
QIcon createAlertIcon(const QString &color, int size) {
    return svgIcon(QStringLiteral("alert-triangle"), color, size);
}
QIcon createControlIcon(
    const QString &name, const QString &color, int size, const QString &hoverColor) {
    return svgIcon(name, color, size, {}, hoverColor);
}

QPixmap appIconPixmap(int size, double dpr) {
    const double dprKey = normalizeIconDpr(dpr);
    const QString key = QStringLiteral("%1|%2").arg(size).arg(dprKey, 0, 'f', 3);
    auto &s = cacheStore();
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        auto it = s.appIconPixmapCache.constFind(key);
        if (it != s.appIconPixmapCache.constEnd()) {
            return it.value();
        }
    }
    const int physPx = std::max(1, static_cast<int>(std::llround(size * dprKey)));
    const QImage scaled = scaledAssetImage(QStringLiteral("app_icon.png"), physPx);
    QPixmap pixmap;
    if (scaled.isNull()) {
        pixmap = QPixmap(physPx, physPx);
        pixmap.fill(Qt::transparent);
    } else {
        pixmap = QPixmap::fromImage(scaled);
    }
    pixmap.setDevicePixelRatio(dprKey);
    std::lock_guard<std::mutex> lock(s.mutex);
    ensureCleanupRegistered(s);
    s.appIconPixmapCache.insert(key, pixmap);
    return pixmap;
}

QPixmap brandPixmap(int size, const QString &color, double dpr) {
    const double dprKey = normalizeIconDpr(dpr);
    const QString key = QStringLiteral("%1|%2|%3").arg(size).arg(color).arg(dprKey, 0, 'f', 3);
    auto &s = cacheStore();
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        auto it = s.brandPixmapCache.constFind(key);
        if (it != s.brandPixmapCache.constEnd()) {
            return it.value();
        }
    }
    const int physPx = std::max(1, static_cast<int>(std::llround(size * dprKey)));
    const QImage scaled = scaledAssetImage(QStringLiteral("tray_icon.png"), physPx);
    QPixmap pixmap;
    if (scaled.isNull()) {
        pixmap = QPixmap(physPx, physPx);
        pixmap.fill(Qt::transparent);
    } else {
        pixmap = QPixmap::fromImage(scaled);
        if (!color.isEmpty()) {
            pixmap = tintPixmap(pixmap, color);
        }
    }
    pixmap.setDevicePixelRatio(dprKey);
    std::lock_guard<std::mutex> lock(s.mutex);
    ensureCleanupRegistered(s);
    s.brandPixmapCache.insert(key, pixmap);
    return pixmap;
}

QImage downscaleImageLanczos3(const QImage &srcIn, const QSize &targetSize) {
    if (srcIn.isNull() || !targetSize.isValid() || targetSize.isEmpty()) {
        return {};
    }
    QImage src = (srcIn.format() == QImage::Format_ARGB32_Premultiplied)
                     ? srcIn
                     : srcIn.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    const int dstW = targetSize.width();
    const int dstH = targetSize.height();
    if (src.width() == dstW && src.height() == dstH) {
        return src;
    }
    if (dstW >= src.width() && dstH >= src.height()) {
        return src.scaled(dstW, dstH, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    }

    if (src.width() >= dstW * 4 || src.height() >= dstH * 4) {
        const int preW = (src.width() >= dstW * 4) ? (dstW * 3) : src.width();
        const int preH = (src.height() >= dstH * 4) ? (dstH * 3) : src.height();
        src = src.scaled(preW, preH, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    }

    const int srcW = src.width();
    const int srcH = src.height();
    const LanczosAxisTaps hx = buildLanczos3AxisTaps(srcW, dstW);
    const LanczosAxisTaps hy = buildLanczos3AxisTaps(srcH, dstH);

    const std::size_t stride = static_cast<std::size_t>(dstW) * 4ULL;
    std::vector<int16_t> tmp(static_cast<std::size_t>(srcH) * stride);
    for (int y = 0; y < srcH; ++y) {
        const auto *row = reinterpret_cast<const QRgb *>(src.constScanLine(y));
        int16_t *outRow = tmp.data() + static_cast<std::size_t>(y) * stride;
        for (int x = 0; x < dstW; ++x) {
            const auto ux = static_cast<std::size_t>(x);
            const int s0 = hx.start[ux];
            const int cnt = hx.count[ux];
            const int32_t *w = hx.weights.data() + hx.offset[ux];
            int32_t aa = kLanczosHalf;
            int32_t rr = kLanczosHalf;
            int32_t gg = kLanczosHalf;
            int32_t bb = kLanczosHalf;
            for (int i = 0; i < cnt; ++i) {
                const QRgb px = row[s0 + i];
                const int32_t wi = w[i];
                aa += wi * static_cast<int32_t>(qAlpha(px));
                rr += wi * static_cast<int32_t>(qRed(px));
                gg += wi * static_cast<int32_t>(qGreen(px));
                bb += wi * static_cast<int32_t>(qBlue(px));
            }
            const std::size_t base = ux * 4ULL;
            outRow[base + 0] = static_cast<int16_t>(aa >> kLanczosShift);
            outRow[base + 1] = static_cast<int16_t>(rr >> kLanczosShift);
            outRow[base + 2] = static_cast<int16_t>(gg >> kLanczosShift);
            outRow[base + 3] = static_cast<int16_t>(bb >> kLanczosShift);
        }
    }

    QImage dst(dstW, dstH, QImage::Format_ARGB32_Premultiplied);
    std::vector<int32_t> acc(stride);
    for (int y = 0; y < dstH; ++y) {
        std::fill(acc.begin(), acc.end(), kLanczosHalf);
        const auto uy = static_cast<std::size_t>(y);
        const int s0 = hy.start[uy];
        const int cnt = hy.count[uy];
        const int32_t *w = hy.weights.data() + hy.offset[uy];
        for (int i = 0; i < cnt; ++i) {
            const int32_t wi = w[i];
            const int16_t *inRow = tmp.data() + static_cast<std::size_t>(s0 + i) * stride;
            for (std::size_t k = 0; k < stride; ++k) {
                acc[k] += wi * inRow[k];
            }
        }
        auto *outRow = reinterpret_cast<QRgb *>(dst.scanLine(y));
        for (int x = 0; x < dstW; ++x) {
            const std::size_t base = static_cast<std::size_t>(x) * 4ULL;
            const int ia = std::clamp(acc[base + 0] >> kLanczosShift, 0, 255);
            const int ir = std::clamp(acc[base + 1] >> kLanczosShift, 0, ia);
            const int ig = std::clamp(acc[base + 2] >> kLanczosShift, 0, ia);
            const int ib = std::clamp(acc[base + 3] >> kLanczosShift, 0, ia);
            outRow[x] = qRgba(ir, ig, ib, ia);
        }
    }
    return dst;
}

const config::NoteTheme &getTheme(const QString &name) {
    return config::themeByName(name);
}

bool isDarkColor(const QString &color) {
    return QColor(color).lightness() < 128;
}

QString deriveTitleFromText(const QString &plainText) {
    if (!plainText.isEmpty()) {
        const QStringList lines = plainText.split(QLatin1Char('\n'));
        for (const QString &line : lines) {
            const QString stripped = line.trimmed();
            if (!stripped.isEmpty()) {
                QStringList words = stripped.split(QRegularExpression(QStringLiteral("\\s+")),
                                                   Qt::SkipEmptyParts);
                if (words.size() > config::kAutoSeedWordCount) {
                    words = words.mid(0, config::kAutoSeedWordCount);
                }
                const QString derived =
                    words.join(QLatin1Char(' ')).left(config::kMaxTitleLength).trimmed();
                if (!derived.isEmpty()) {
                    return derived;
                }
            }
        }
    }
    return QString::fromLatin1(config::kDefaultNoteTitle);
}

QRect availableScreenGeometry(const QScreen *screen) {
    if (!screen) {
        return {};
    }
    QRect avail = screen->availableGeometry();
    const QRect geom = screen->geometry();
    if (!geom.isValid() || geom.isEmpty()) {
        return avail;
    }
    if (!avail.isValid() || avail.isEmpty()) {
        return geom;
    }
    if (!geom.contains(avail)) {
        const qreal rawDpr = screen->devicePixelRatio();
        const double dpr = (rawDpr > 0.0) ? static_cast<double>(rawDpr) : 1.0;
        if (dpr > 1.0) {
            const int dx = avail.left() - geom.left();
            const int dy = avail.top() - geom.top();
            if (dx > 0) {
                avail.moveLeft(geom.left() + static_cast<int>(std::llround(dx / dpr)));
            }
            if (dy > 0) {
                avail.moveTop(geom.top() + static_cast<int>(std::llround(dy / dpr)));
            }
        }
        avail = avail.intersected(geom);
        if (avail.isEmpty()) {
            return geom;
        }
    }
    return avail;
}

QRect clampRectToAvailable(const QRect &rect, const QRect &available) {
    if (rect.isEmpty() || available.isEmpty()) {
        return rect;
    }
    const int width = std::min(rect.width(), available.width());
    const int height = std::min(rect.height(), available.height());
    const int maxX = available.left() + available.width() - width;
    const int maxY = available.top() + available.height() - height;
    const int x = std::max(available.left(), std::min(rect.x(), maxX));
    const int y = std::max(available.top(), std::min(rect.y(), maxY));
    return QRect(x, y, width, height);
}

QByteArray encodeSavedGeometry(const QRect &rect) {
    QByteArray ba;
    QDataStream stream(&ba, QIODevice::WriteOnly);
    stream.setVersion(QDataStream::Qt_4_0);
    stream << kSaveGeometryMagic << quint16{3} << quint16{0} << rect << rect;
    return ba;
}

std::optional<QByteArray> isFutureSavedGeometry(const QByteArray &geometryData) {
    if (geometryData.size() < 8) {
        return std::nullopt;
    }
    QDataStream stream(geometryData);
    stream.setVersion(QDataStream::Qt_4_0);
    quint32 magic = 0;
    quint16 major = 0;
    stream >> magic >> major;
    if (stream.status() == QDataStream::Ok && magic == kSaveGeometryMagic && major > 3) {
        return geometryData;
    }
    return std::nullopt;
}

std::optional<QRect> decodeSavedGeometry(const QByteArray &geometryData) {
    if (geometryData.size() < 8) {
        return std::nullopt;
    }
    QDataStream stream(geometryData);
    stream.setVersion(QDataStream::Qt_4_0);
    quint32 magic = 0;
    quint16 major = 0;
    quint16 minor = 0;
    stream >> magic >> major >> minor;
    if (stream.status() != QDataStream::Ok || magic != kSaveGeometryMagic ||
        major < 1 || major > 3) {
        return std::nullopt;
    }
    QRect frame;
    QRect normal;
    stream >> frame >> normal;
    if (stream.status() != QDataStream::Ok) {
        return std::nullopt;
    }
    if (normal.isValid() && !normal.isEmpty()) {
        return normal;
    }
    if (frame.isValid() && !frame.isEmpty()) {
        return frame;
    }
    return std::nullopt;
}

QScreen *screenForRect(const QRect &rect, QScreen *fallbackScreen) {
    const QList<QScreen *> screens = QGuiApplication::screens();
    if (!screens.isEmpty() && rect.isValid() && !rect.isEmpty()) {
        qint64 bestArea = 0;
        QScreen *bestScreen = nullptr;
        bool hasNearest = false;
        qint64 nearestDist = 0;
        QScreen *nearestScreen = nullptr;
        const QPoint center = rect.center();

        for (QScreen *scr : screens) {
            const QRect bounds = screenBounds(scr);
            if (bounds.isEmpty()) {
                continue;
            }
            const QRect inter = bounds.intersected(rect);
            if (!inter.isEmpty()) {
                const qint64 area = static_cast<qint64>(inter.width()) * inter.height();
                if (area > bestArea) {
                    bestArea = area;
                    bestScreen = scr;
                }
            }
            const QPoint scrCenter = bounds.center();
            const qint64 dx = center.x() - scrCenter.x();
            const qint64 dy = center.y() - scrCenter.y();
            const qint64 dist = dx * dx + dy * dy;
            if (!hasNearest || dist < nearestDist) {
                hasNearest = true;
                nearestDist = dist;
                nearestScreen = scr;
            }
        }
        if (bestScreen) {
            return bestScreen;
        }
        if (nearestScreen) {
            return nearestScreen;
        }
    }
    if (rect.isValid()) {
        if (QScreen *atCenter = QGuiApplication::screenAt(rect.center())) {
            return atCenter;
        }
    }
    return fallbackScreen ? fallbackScreen : QGuiApplication::primaryScreen();
}

std::optional<QRect> restoreFramelessGeometry(
    QWidget *widget,
    const QByteArray &geometryData,
    int minWidth,
    int minHeight,
    bool clamp) {
    if (!widget || geometryData.isEmpty()) {
        return std::nullopt;
    }
    if (const auto rect = decodeSavedGeometry(geometryData)) {
        QRect target(
            rect->x(),
            rect->y(),
            std::max(minWidth, rect->width()),
            std::max(minHeight, rect->height()));
        if (clamp) {
            QScreen *screen = screenForRect(target, widget->screen());
            const QRect available = availableScreenGeometry(screen);
            if (available.isValid() && !available.isEmpty()) {
                target = clampRectToAvailable(target, available);
            }
        }
        widget->setGeometry(target);
        return target;
    }
    if (const auto futureBa = isFutureSavedGeometry(geometryData)) {
        if (widget->restoreGeometry(*futureBa)) {
            return widget->geometry();
        }
    }
    return std::nullopt;
}

void clearCachesForTest() {
    cleanupPixmapCaches();
    auto &s = cacheStore();
    std::lock_guard<std::mutex> lock(s.mutex);
    s.scaledAssetImageCache.clear();
    s.svgSources.clear();
}

}  // namespace washi::utils
