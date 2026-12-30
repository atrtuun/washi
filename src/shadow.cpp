#include "shadow.h"

#include <QColor>
#include <QCoreApplication>
#include <QHash>
#include <QImage>
#include <QObject>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPointF>
#include <QRectF>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <vector>

namespace washi::shadow {

namespace {

constexpr int kShadowPatchBase = 128;

struct ShadowCaches {
    bool registered = false;
    std::mutex mutex;
    QHash<QString, RoundedShadowPatch> roundedCache;
    QHash<QString, QPixmap> circleCache;
};

ShadowCaches &shadowCaches() {
    static ShadowCaches caches;
    return caches;
}

void cleanupShadowCaches() {
    auto &c = shadowCaches();
    std::lock_guard<std::mutex> lock(c.mutex);
    c.roundedCache.clear();
    c.circleCache.clear();
    c.registered = false;
}

void ensureCleanupRegistered(ShadowCaches &c) {
    if (!c.registered) {
        if (auto *app = QCoreApplication::instance()) {
            c.registered = true;
            QObject::connect(app, &QCoreApplication::aboutToQuit, cleanupShadowCaches);
        }
    }
}

double normalizeDpr(double dpr) {
    return std::round(std::max(1.0, dpr) * 1000.0) / 1000.0;
}

QPixmap renderCachedShadow(
    const QPainterPath &path,
    const QPainterPath &clearPath,
    int logicalSize,
    double dprKey,
    int blur,
    int offsetY,
    int alpha) {
    const int phys = std::max(1, static_cast<int>(std::llround(logicalSize * dprKey)));
    QImage alphaImg(phys, phys, QImage::Format_Alpha8);
    alphaImg.setDevicePixelRatio(dprKey);
    alphaImg.fill(0);

    {
        QPainter pAlpha(&alphaImg);
        pAlpha.setRenderHint(QPainter::Antialiasing);
        pAlpha.setPen(Qt::NoPen);
        pAlpha.setBrush(QColor(0, 0, 0, 255));
        pAlpha.translate(0.0, offsetY);
        pAlpha.drawPath(path);
    }

    std::vector<uint8_t> buf(static_cast<std::size_t>(phys) * phys, 0);
    for (int y = 0; y < phys; ++y) {
        std::memcpy(
            buf.data() + static_cast<std::size_t>(y) * phys,
            alphaImg.constScanLine(y),
            static_cast<std::size_t>(phys));
    }

    if (blur > 0) {
        const double sigma = std::max(0.5, (static_cast<double>(blur) * dprKey) / 3.8);
        const int radius = std::max(
            1,
            static_cast<int>(std::floor(std::sqrt((12.0 * sigma * sigma / 3.0) + 1.0) * 0.5)));
        const int window = 2 * radius + 1;
        std::vector<uint8_t> tmp(buf.size(), 0);

        auto boxH = [&](const uint8_t *src, uint8_t *dst) {
            for (int y = 0; y < phys; ++y) {
                const uint8_t *row = src + static_cast<std::size_t>(y) * phys;
                uint8_t *outRow = dst + static_cast<std::size_t>(y) * phys;
                int sum = 0;
                for (int i = 0; i <= radius && i < phys; ++i) {
                    sum += static_cast<int>(row[i]);
                }
                for (int x = 0; x < phys; ++x) {
                    outRow[x] = static_cast<uint8_t>((sum + window / 2) / window);
                    const int rem = (x - radius >= 0) ? static_cast<int>(row[x - radius]) : 0;
                    const int add =
                        (x + radius + 1 < phys) ? static_cast<int>(row[x + radius + 1]) : 0;
                    sum += add - rem;
                }
            }
        };

        auto boxV = [&](const uint8_t *src, uint8_t *dst) {
            for (int x = 0; x < phys; ++x) {
                int sum = 0;
                for (int i = 0; i <= radius && i < phys; ++i) {
                    sum += static_cast<int>(src[static_cast<std::size_t>(i) * phys + x]);
                }
                for (int y = 0; y < phys; ++y) {
                    dst[static_cast<std::size_t>(y) * phys + x] =
                        static_cast<uint8_t>((sum + window / 2) / window);
                    const int rem =
                        (y - radius >= 0)
                            ? static_cast<int>(src[static_cast<std::size_t>(y - radius) * phys + x])
                            : 0;
                    const int add =
                        (y + radius + 1 < phys)
                            ? static_cast<int>(
                                  src[static_cast<std::size_t>(y + radius + 1) * phys + x])
                            : 0;
                    sum += add - rem;
                }
            }
        };

        for (int pass = 0; pass < 3; ++pass) {
            boxH(buf.data(), tmp.data());
            boxV(tmp.data(), buf.data());
        }
    }

    QImage out(phys, phys, QImage::Format_ARGB32_Premultiplied);
    out.setDevicePixelRatio(dprKey);
    const int clampedAlpha = std::clamp(alpha, 0, 255);
    for (int y = 0; y < phys; ++y) {
        const uint8_t *row = buf.data() + static_cast<std::size_t>(y) * phys;
        auto *dst = reinterpret_cast<QRgb *>(out.scanLine(y));
        for (int x = 0; x < phys; ++x) {
            const uint32_t aOut = static_cast<uint32_t>((row[x] * clampedAlpha + 127) / 255);
            dst[x] = aOut << 24;
        }
    }

    {
        QPainter painter(&out);
        painter.setCompositionMode(QPainter::CompositionMode_Clear);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        painter.setBrush(Qt::black);
        painter.drawPath(clearPath);
    }

    QPixmap pixmap = QPixmap::fromImage(out);
    pixmap.setDevicePixelRatio(dprKey);
    return pixmap;
}

}  // namespace

RoundedShadowPatch roundedShadowPatch(
    double dpr,
    int blur,
    int offsetY,
    int alpha,
    int gutter,
    int radius) {
    const double dprKey = normalizeDpr(dpr);
    const QString key = QStringLiteral("%1|%2|%3|%4|%5|%6")
                            .arg(dprKey, 0, 'f', 3)
                            .arg(blur)
                            .arg(offsetY)
                            .arg(alpha)
                            .arg(gutter)
                            .arg(radius);
    auto &c = shadowCaches();
    {
        std::lock_guard<std::mutex> lock(c.mutex);
        auto it = c.roundedCache.constFind(key);
        if (it != c.roundedCache.constEnd()) {
            return it.value();
        }
    }

    const int base = kShadowPatchBase;
    const int ml = gutter + radius;
    const int mr = gutter + radius;
    const int mt = gutter + radius;
    int mb = gutter + radius + std::max(0, offsetY);
    mb = ((mb + 3) / 4) * 4;

    QPainterPath path;
    path.addRoundedRect(
        QRectF(gutter, gutter, base - 2 * gutter, base - 2 * gutter), radius, radius);
    QPainterPath clearPath;
    const double innerRadius = std::max(1.0, static_cast<double>(radius) - 1.0);
    clearPath.addRoundedRect(
        QRectF(
            gutter + 1,
            gutter + 1,
            base - 2 * (gutter + 1),
            base - 2 * (gutter + 1)),
        innerRadius,
        innerRadius);

    RoundedShadowPatch entry{
        renderCachedShadow(path, clearPath, base, dprKey, blur, offsetY, alpha),
        ml,
        mt,
        mr,
        mb,
    };

    std::lock_guard<std::mutex> lock(c.mutex);
    ensureCleanupRegistered(c);
    c.roundedCache.insert(key, entry);
    return entry;
}

void paintRoundedShadow(
    QPainter &painter,
    const QRect &targetRect,
    double dpr,
    int blur,
    int offsetY,
    int alpha,
    int gutter,
    int radius) {
    const QRect shadowRect = targetRect.adjusted(-gutter, -gutter, gutter, gutter);
    const int dw = shadowRect.width();
    const int dh = shadowRect.height();
    if (dw <= 0 || dh <= 0) {
        return;
    }

    const double dprKey = normalizeDpr(dpr);
    const RoundedShadowPatch patch =
        roundedShadowPatch(dprKey, blur, offsetY, alpha, gutter, radius);

    const int ml = std::min(patch.marginLeft, dw / 2);
    const int mr = std::min(patch.marginRight, dw - ml);
    const int mt = std::min(patch.marginTop, dh / 2);
    const int mb = std::min(patch.marginBottom, dh - mt);
    const int centerW = std::max(0, dw - ml - mr);
    const int centerH = std::max(0, dh - mt - mb);
    const int sw = kShadowPatchBase;
    const int sh = kShadowPatchBase;

    painter.save();
    painter.translate(shadowRect.topLeft());
    painter.setRenderHint(
        QPainter::SmoothPixmapTransform,
        std::abs(dprKey - std::round(dprKey)) > 1e-3);

    // Corners
    painter.drawPixmap(
        QRectF(0, 0, ml, mt),
        patch.pixmap,
        QRectF(0, 0, ml * dprKey, mt * dprKey));
    painter.drawPixmap(
        QRectF(dw - mr, 0, mr, mt),
        patch.pixmap,
        QRectF((sw - mr) * dprKey, 0, mr * dprKey, mt * dprKey));
    painter.drawPixmap(
        QRectF(0, dh - mb, ml, mb),
        patch.pixmap,
        QRectF(0, (sh - mb) * dprKey, ml * dprKey, mb * dprKey));
    painter.drawPixmap(
        QRectF(dw - mr, dh - mb, mr, mb),
        patch.pixmap,
        QRectF((sw - mr) * dprKey, (sh - mb) * dprKey, mr * dprKey, mb * dprKey));

    // Edges
    if (centerW > 0) {
        const double srcCw = (sw - ml - mr) * dprKey;
        painter.drawPixmap(
            QRectF(ml, 0, centerW, mt),
            patch.pixmap,
            QRectF(ml * dprKey, 0, srcCw, mt * dprKey));
        painter.drawPixmap(
            QRectF(ml, dh - mb, centerW, mb),
            patch.pixmap,
            QRectF(ml * dprKey, (sh - mb) * dprKey, srcCw, mb * dprKey));
    }
    if (centerH > 0) {
        const double srcCh = (sh - mt - mb) * dprKey;
        painter.drawPixmap(
            QRectF(0, mt, ml, centerH),
            patch.pixmap,
            QRectF(0, mt * dprKey, ml * dprKey, srcCh));
        painter.drawPixmap(
            QRectF(dw - mr, mt, mr, centerH),
            patch.pixmap,
            QRectF((sw - mr) * dprKey, mt * dprKey, mr * dprKey, srcCh));
    }
    painter.restore();
}

QPixmap circleShadowPixmap(
    double dpr,
    int diameter,
    int gutter,
    int blur,
    int offsetY,
    int alpha) {
    const double dprKey = normalizeDpr(dpr);
    const QString key = QStringLiteral("%1|%2|%3|%4|%5|%6")
                            .arg(dprKey, 0, 'f', 3)
                            .arg(diameter)
                            .arg(gutter)
                            .arg(blur)
                            .arg(offsetY)
                            .arg(alpha);
    auto &c = shadowCaches();
    {
        std::lock_guard<std::mutex> lock(c.mutex);
        auto it = c.circleCache.constFind(key);
        if (it != c.circleCache.constEnd()) {
            return it.value();
        }
    }

    const int size = diameter + 2 * gutter;
    QPainterPath path;
    path.addEllipse(QRectF(gutter, gutter, diameter, diameter));

    QPainterPath clearPath;
    clearPath.addEllipse(QRectF(
        gutter + 1,
        gutter + 1,
        std::max(1.0, static_cast<double>(diameter) - 2.0),
        std::max(1.0, static_cast<double>(diameter) - 2.0)));

    const QPixmap pixmap =
        renderCachedShadow(path, clearPath, size, dprKey, blur, offsetY, alpha);

    std::lock_guard<std::mutex> lock(c.mutex);
    ensureCleanupRegistered(c);
    c.circleCache.insert(key, pixmap);
    return pixmap;
}

void paintCircleShadow(
    QPainter &painter,
    const QRect &targetRect,
    double dpr,
    int diameter,
    int gutter,
    int blur,
    int offsetY,
    int alpha,
    double scale,
    double opacity) {
    const QRectF shadowRect(targetRect.adjusted(-gutter, -gutter, gutter, gutter));
    if (shadowRect.width() <= 0.0 || shadowRect.height() <= 0.0) {
        return;
    }

    const QPixmap pixmap =
        circleShadowPixmap(dpr, diameter, gutter, blur, offsetY, alpha);

    painter.save();
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    painter.setOpacity(std::max(0.0, std::min(1.0, opacity)));
    if (std::abs(scale - 1.0) > 1e-4) {
        const QPointF center = shadowRect.center();
        painter.translate(center);
        painter.scale(scale, scale);
        painter.translate(-center);
    }
    painter.drawPixmap(
        shadowRect,
        pixmap,
        QRectF(0, 0, pixmap.width(), pixmap.height()));
    painter.restore();
}

}  // namespace washi::shadow
