#include "note_decorator.h"

#include "decorator_manager.h"
#include "qt_compat.h"
#include "utils.h"

#include <QCoreApplication>
#include <QFile>
#include <QHash>
#include <QObject>
#include <QPainter>
#include <QStringList>
#include <QSvgRenderer>

#include <algorithm>
#include <cmath>
#include <mutex>
#include <optional>

namespace washi {

namespace {

constexpr int kScaledPixmapCacheLimit = 32;
constexpr std::size_t kScaledPixmapCacheMaxBytes = 8ULL * 1024ULL * 1024ULL;

struct ScaledPixmapEntry {
    QPixmap pixmap;
    std::size_t bytes = 0;
};

struct DecoratorCaches {
    bool postRoutineRegistered = false;
    std::mutex mutex;
    QHash<QString, std::weak_ptr<const NoteDecorator::CachedSource>> sourceImages;
    QHash<QString, std::weak_ptr<const QImage>> flippedImages;
    QHash<QString, ScaledPixmapEntry> scaledPixmaps;
    QStringList scaledLruOrder;
    std::size_t scaledPixmapBytes = 0;
};

DecoratorCaches &decoratorCaches() {
    static DecoratorCaches c;
    return c;
}

void removeScaledForCacheKeyLocked(DecoratorCaches &c, qint64 cacheKey) {
    if (cacheKey == 0) {
        return;
    }
    const QString keyPrefix = QString::number(cacheKey) + QLatin1Char('|');
    for (auto it = c.scaledPixmaps.begin(); it != c.scaledPixmaps.end();) {
        if (it.key().startsWith(keyPrefix)) {
            c.scaledPixmapBytes =
                (c.scaledPixmapBytes >= it.value().bytes)
                    ? (c.scaledPixmapBytes - it.value().bytes)
                    : 0;
            it = c.scaledPixmaps.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = c.scaledLruOrder.begin(); it != c.scaledLruOrder.end();) {
        if (it->startsWith(keyPrefix)) {
            it = c.scaledLruOrder.erase(it);
        } else {
            ++it;
        }
    }
}

void removeScaledForSvgPathLocked(DecoratorCaches &c, const QString &svgPath) {
    if (svgPath.isEmpty()) {
        return;
    }
    const QString keyPrefix = QStringLiteral("svg|") + svgPath + QLatin1Char('|');
    for (auto it = c.scaledPixmaps.begin(); it != c.scaledPixmaps.end();) {
        if (it.key().startsWith(keyPrefix)) {
            c.scaledPixmapBytes =
                (c.scaledPixmapBytes >= it.value().bytes)
                    ? (c.scaledPixmapBytes - it.value().bytes)
                    : 0;
            it = c.scaledPixmaps.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = c.scaledLruOrder.begin(); it != c.scaledLruOrder.end();) {
        if (it->startsWith(keyPrefix)) {
            it = c.scaledLruOrder.erase(it);
        } else {
            ++it;
        }
    }
}

void pruneExpiredLocked(DecoratorCaches &c) {
    for (auto it = c.sourceImages.begin(); it != c.sourceImages.end();) {
        if (it.value().expired()) {
            it = c.sourceImages.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = c.flippedImages.begin(); it != c.flippedImages.end();) {
        if (it.value().expired()) {
            it = c.flippedImages.erase(it);
        } else {
            ++it;
        }
    }
}

void cleanupDecoratorPixmaps() {
    auto &c = decoratorCaches();
    std::lock_guard<std::mutex> lock(c.mutex);
    c.scaledPixmaps.clear();
    c.scaledLruOrder.clear();
    c.scaledPixmapBytes = 0;
    c.postRoutineRegistered = false;
}

void ensureCleanupRegistered(DecoratorCaches &c) {
    if (!c.postRoutineRegistered) {
        if (auto *app = QCoreApplication::instance()) {
            c.postRoutineRegistered = true;
            QObject::connect(app, &QCoreApplication::aboutToQuit, cleanupDecoratorPixmaps);
        }
    }
}

std::optional<QPixmap> lookupScaledPixmap(const QString &key) {
    auto &c = decoratorCaches();
    std::lock_guard<std::mutex> lock(c.mutex);
    auto it = c.scaledPixmaps.constFind(key);
    if (it != c.scaledPixmaps.constEnd()) {
        c.scaledLruOrder.removeOne(key);
        c.scaledLruOrder.append(key);
        return it.value().pixmap;
    }
    return std::nullopt;
}

QPixmap storeScaledPixmap(
    const QString &key, const QPixmap &pixmap, std::size_t entryBytes) {
    if (entryBytes > kScaledPixmapCacheMaxBytes) {
        return pixmap;
    }
    auto &c = decoratorCaches();
    std::lock_guard<std::mutex> lock(c.mutex);
    ensureCleanupRegistered(c);
    if (auto existing = c.scaledPixmaps.constFind(key);
        existing != c.scaledPixmaps.constEnd()) {
        c.scaledLruOrder.removeOne(key);
        c.scaledLruOrder.append(key);
        return existing.value().pixmap;
    }
    while ((c.scaledPixmaps.size() >= kScaledPixmapCacheLimit ||
            c.scaledPixmapBytes + entryBytes > kScaledPixmapCacheMaxBytes) &&
           !c.scaledLruOrder.isEmpty()) {
        const QString evict = c.scaledLruOrder.takeFirst();
        auto evIt = c.scaledPixmaps.find(evict);
        if (evIt != c.scaledPixmaps.end()) {
            c.scaledPixmapBytes =
                (c.scaledPixmapBytes >= evIt.value().bytes)
                    ? (c.scaledPixmapBytes - evIt.value().bytes)
                    : 0;
            c.scaledPixmaps.erase(evIt);
        }
    }
    c.scaledPixmaps.insert(key, ScaledPixmapEntry{pixmap, entryBytes});
    c.scaledPixmapBytes += entryBytes;
    c.scaledLruOrder.append(key);
    return pixmap;
}

double normalizeDprKey(double dpr) {
    return std::round(std::max(1.0, dpr) * 1000.0) / 1000.0;
}

QString scaledDisplayKey(qint64 cacheKey, int width, int height, double dprKey) {
    return QStringLiteral("%1|%2|%3|%4")
        .arg(cacheKey)
        .arg(width)
        .arg(height)
        .arg(dprKey, 0, 'f', 3);
}

QString scaledSvgKey(
    const QString &svgPath,
    int width,
    int height,
    double dprKey,
    bool flipH,
    bool flipV) {
    return QStringLiteral("svg|%1|%2|%3|%4|%5|%6")
        .arg(svgPath)
        .arg(flipH ? 1 : 0)
        .arg(flipV ? 1 : 0)
        .arg(width)
        .arg(height)
        .arg(dprKey, 0, 'f', 3);
}

void renderSvgToPainter(
    QPainter &painter,
    QSvgRenderer &renderer,
    const QRectF &targetRect,
    bool flipH,
    bool flipV) {
    painter.save();
    if (flipH || flipV) {
        painter.translate(
            targetRect.x() + (flipH ? targetRect.width() : 0.0),
            targetRect.y() + (flipV ? targetRect.height() : 0.0));
        painter.scale(flipH ? -1.0 : 1.0, flipV ? -1.0 : 1.0);
    } else if (targetRect.x() != 0.0 || targetRect.y() != 0.0) {
        painter.translate(targetRect.topLeft());
    }
    renderer.render(&painter, QRectF(0.0, 0.0, targetRect.width(), targetRect.height()));
    painter.restore();
}

void renderSvgDirect(
    QPainter &painter,
    const QByteArray &svgData,
    const QRect &rect,
    bool flipH,
    bool flipV) {
    if (svgData.isEmpty() || rect.isEmpty()) {
        return;
    }
    QSvgRenderer renderer(svgData);
    if (!renderer.isValid()) {
        return;
    }
    renderSvgToPainter(painter, renderer, QRectF(rect), flipH, flipV);
}

QPixmap scaledDisplayPixmap(const QImage &image, int width, int height, double dpr) {
    if (width <= 0 || height <= 0 || image.isNull()) {
        return {};
    }
    const double dprKey = normalizeDprKey(dpr);
    const QString key = scaledDisplayKey(image.cacheKey(), width, height, dprKey);
    if (auto hit = lookupScaledPixmap(key)) {
        return *hit;
    }

    const int physW = std::max(1, static_cast<int>(std::llround(width * dprKey)));
    const int physH = std::max(1, static_cast<int>(std::llround(height * dprKey)));
    const QImage scaled =
        (image.width() == physW && image.height() == physH)
            ? image
            : utils::downscaleImageLanczos3(image, QSize(physW, physH));
    QPixmap pixmap = QPixmap::fromImage(scaled);
    pixmap.setDevicePixelRatio(dprKey);

    const std::size_t entryBytes =
        static_cast<std::size_t>(physW) * static_cast<std::size_t>(physH) * 4ULL;
    return storeScaledPixmap(key, pixmap, entryBytes);
}

QPixmap scaledSvgPixmap(
    const QString &svgPath,
    const QByteArray &svgData,
    int width,
    int height,
    double dpr,
    bool flipH,
    bool flipV) {
    if (width <= 0 || height <= 0 || svgData.isEmpty()) {
        return {};
    }
    const double dprKey = normalizeDprKey(dpr);
    const QString key = scaledSvgKey(svgPath, width, height, dprKey, flipH, flipV);
    if (auto hit = lookupScaledPixmap(key)) {
        return *hit;
    }

    QSvgRenderer renderer(svgData);
    if (!renderer.isValid()) {
        return {};
    }

    const int physW = std::max(1, static_cast<int>(std::llround(width * dprKey)));
    const int physH = std::max(1, static_cast<int>(std::llround(height * dprKey)));
    const bool supersample = (physW < 48 || physH < 48);
    const int renderW = supersample ? (physW * 2) : physW;
    const int renderH = supersample ? (physH * 2) : physH;

    QImage rendered(renderW, renderH, QImage::Format_ARGB32_Premultiplied);
    rendered.fill(Qt::transparent);
    {
        QPainter painter(&rendered);
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
        renderSvgToPainter(
            painter,
            renderer,
            QRectF(0.0, 0.0, static_cast<double>(renderW), static_cast<double>(renderH)),
            flipH,
            flipV);
    }
    if (supersample) {
        rendered = utils::downscaleImageLanczos3(rendered, QSize(physW, physH));
    }
    QPixmap pixmap = QPixmap::fromImage(rendered);
    pixmap.setDevicePixelRatio(dprKey);

    const std::size_t entryBytes =
        static_cast<std::size_t>(physW) * static_cast<std::size_t>(physH) * 4ULL;
    return storeScaledPixmap(key, pixmap, entryBytes);
}

}  // namespace

NoteDecorator::NoteDecorator(
    QWidget *parent,
    const QString &decoratorId,
    double opacity,
    bool flipH,
    bool flipV,
    bool deferred)
    : QWidget(parent),
      m_decoratorId(decoratorId),
      m_opacity(opacity),
      m_flipH(flipH),
      m_flipV(flipV) {
    setAttribute(Qt::WA_TransparentForMouseEvents, true);
    setAttribute(Qt::WA_TranslucentBackground, true);

    m_resizeSettleTimer = new QTimer(this);
    m_resizeSettleTimer->setSingleShot(true);
    m_resizeSettleTimer->setInterval(kResizeSettleMs);
    connect(m_resizeSettleTimer, &QTimer::timeout, this, [this]() {
        if (!m_liveResizePreview) {
            return;
        }
        m_liveResizePreview = false;
        update();
    });

    if (!deferred) {
        loadImage();
    }
}

NoteDecorator::~NoteDecorator() {
    releaseOwnedImages();
}

void NoteDecorator::ensureImageLoaded() {
    if (!m_imageLoaded) {
        loadImage();
    }
}

void NoteDecorator::setDecorator(const QString &decoratorId) {
    if (m_decoratorId == decoratorId && m_imageLoaded) {
        return;
    }
    m_resizeSettleTimer->stop();
    m_liveResizePreview = false;
    m_hasPainted = false;
    m_decoratorId = decoratorId;
    m_imageLoaded = false;
    loadImage();
    update();
}

void NoteDecorator::setOpacity(double opacity) {
    const double clamped = std::max(0.05, std::min(1.0, opacity));
    if (std::abs(m_opacity - clamped) < 1e-6) {
        return;
    }
    m_opacity = clamped;
    update();
}

void NoteDecorator::setFlip(bool flipH, bool flipV) {
    if (m_flipH != flipH || m_flipV != flipV) {
        m_resizeSettleTimer->stop();
        m_liveResizePreview = false;
        m_flipH = flipH;
        m_flipV = flipV;
        releaseOwnedFlippedImage();
        update();
    }
}

void NoteDecorator::releaseOwnedFlippedImage() const {
    if (!m_cachedFlipped) {
        m_cachedFlippedKey.clear();
        return;
    }
    const qint64 oldKey = m_cachedFlipped->cacheKey();
    const QString oldMapKey = m_cachedFlippedKey;
    m_cachedFlipped.reset();
    m_cachedFlippedKey.clear();

    bool freed = false;
    {
        auto &c = decoratorCaches();
        std::lock_guard<std::mutex> lock(c.mutex);
        if (!oldMapKey.isEmpty()) {
            auto it = c.flippedImages.find(oldMapKey);
            if (it != c.flippedImages.end() && it.value().expired()) {
                c.flippedImages.erase(it);
                removeScaledForCacheKeyLocked(c, oldKey);
                freed = true;
            }
        }
    }
    if (freed) {
        decorators::releaseTemporaryImageHeap();
    }
}

void NoteDecorator::releaseOwnedImages() {
    const qint64 oldSrcKey = m_cachedSource ? m_cachedSource->image.cacheKey() : 0;
    const bool oldSrcIsSvg = m_cachedSource && m_cachedSource->isSvg();
    const QString oldSrcPath = m_imagePath;
    const qint64 oldFlipKey = m_cachedFlipped ? m_cachedFlipped->cacheKey() : 0;
    const QString oldFlipMapKey = m_cachedFlippedKey;

    m_cachedFlipped.reset();
    m_cachedFlippedKey.clear();
    m_cachedSource.reset();
    m_imagePath.clear();

    bool freed = false;
    {
        auto &c = decoratorCaches();
        std::lock_guard<std::mutex> lock(c.mutex);
        if (!oldFlipMapKey.isEmpty()) {
            auto it = c.flippedImages.find(oldFlipMapKey);
            if (it != c.flippedImages.end() && it.value().expired()) {
                c.flippedImages.erase(it);
                removeScaledForCacheKeyLocked(c, oldFlipKey);
                freed = true;
            }
        }
        if (!oldSrcPath.isEmpty()) {
            auto it = c.sourceImages.find(oldSrcPath);
            if (it != c.sourceImages.end() && it.value().expired()) {
                c.sourceImages.erase(it);
                if (oldSrcIsSvg) {
                    removeScaledForSvgPathLocked(c, oldSrcPath);
                } else {
                    removeScaledForCacheKeyLocked(c, oldSrcKey);
                }
                freed = true;
            }
        }
        pruneExpiredLocked(c);
    }
    if (freed) {
        decorators::releaseTemporaryImageHeap();
    }
}

void NoteDecorator::loadImage() {
    m_imageLoaded = true;

    std::shared_ptr<const CachedSource> prevSource = std::move(m_cachedSource);
    const QString prevPath = m_imagePath;
    const qint64 prevSrcKey = prevSource ? prevSource->image.cacheKey() : 0;
    const bool prevSrcIsSvg = prevSource && prevSource->isSvg();
    std::shared_ptr<const QImage> prevFlipped = std::move(m_cachedFlipped);
    const QString prevFlipMapKey = m_cachedFlippedKey;
    const qint64 prevFlipKey = prevFlipped ? prevFlipped->cacheKey() : 0;
    m_cachedFlippedKey.clear();

    const QString path =
        (m_decoratorId.isEmpty() || m_decoratorId == QLatin1String("none") ||
         m_decoratorId == QLatin1String("off"))
            ? QString()
            : decorators::getDecoratorImagePath(m_decoratorId);

    std::shared_ptr<const CachedSource> nextSource;
    if (!path.isEmpty()) {
        auto &c = decoratorCaches();
        {
            std::lock_guard<std::mutex> lock(c.mutex);
            auto it = c.sourceImages.find(path);
            if (it != c.sourceImages.end()) {
                nextSource = it.value().lock();
                if (!nextSource) {
                    c.sourceImages.erase(it);
                }
            }
        }
        if (!nextSource) {
            if (path.endsWith(QLatin1String(".svg"), Qt::CaseInsensitive)) {
                QFile f(path);
                if (f.open(QIODevice::ReadOnly)) {
                    QByteArray svgBytes = f.readAll();
                    QSvgRenderer renderer(svgBytes);
                    if (renderer.isValid()) {
                        QSizeF sz = renderer.viewBoxF().size();
                        if (sz.isEmpty()) {
                            sz = QSizeF(renderer.defaultSize());
                        }
                        const double ar =
                            (sz.width() > 0.0 && sz.height() > 0.0)
                                ? (sz.width() / sz.height())
                                : 1.0;
                        auto created = std::make_shared<CachedSource>(
                            CachedSource{QImage{}, std::move(svgBytes), ar});
                        std::lock_guard<std::mutex> lock(c.mutex);
                        if (auto it = c.sourceImages.find(path);
                            it != c.sourceImages.end()) {
                            if (auto existing = it.value().lock()) {
                                nextSource = std::move(existing);
                            }
                        }
                        if (!nextSource) {
                            nextSource = std::move(created);
                            c.sourceImages.insert(path, nextSource);
                        }
                    }
                }
            } else {
                double ar = 1.0;
                QImage img = decorators::loadScaledDecoratorImage(
                    path, decorators::kMaxDecoratorCachePx, &ar);
                if (!img.isNull()) {
                    if (img.format() == QImage::Format_ARGB32) {
                        for (int y = 0; y < img.height(); ++y) {
                            auto *row = reinterpret_cast<QRgb *>(img.scanLine(y));
                            for (int x = 0; x < img.width(); ++x) {
                                row[x] = qPremultiply(row[x]);
                            }
                        }
                        img.reinterpretAsFormat(QImage::Format_ARGB32_Premultiplied);
                    } else if (img.format() != QImage::Format_ARGB32_Premultiplied) {
                        QImage converted(img.size(), QImage::Format_ARGB32_Premultiplied);
                        converted.fill(Qt::transparent);
                        QPainter p(&converted);
                        p.setCompositionMode(QPainter::CompositionMode_Source);
                        p.drawImage(0, 0, img);
                        p.end();
                        img = std::move(converted);
                    }
                    auto created = std::make_shared<CachedSource>(
                        CachedSource{std::move(img), QByteArray{}, ar});
                    std::lock_guard<std::mutex> lock(c.mutex);
                    if (auto it = c.sourceImages.find(path); it != c.sourceImages.end()) {
                        if (auto existing = it.value().lock()) {
                            nextSource = std::move(existing);
                        }
                    }
                    if (!nextSource) {
                        nextSource = std::move(created);
                        c.sourceImages.insert(path, nextSource);
                    }
                }
            }
        }
    }

    if (nextSource && (!nextSource->image.isNull() || nextSource->isSvg())) {
        m_cachedSource = std::move(nextSource);
        m_imagePath = path;
        m_aspectRatio = m_cachedSource->aspectRatio;
    } else {
        m_cachedSource.reset();
        m_imagePath.clear();
        m_aspectRatio = 1.0;
    }

    prevFlipped.reset();
    prevSource.reset();

    bool freed = false;
    if (!prevFlipMapKey.isEmpty() || !prevPath.isEmpty()) {
        auto &c = decoratorCaches();
        std::lock_guard<std::mutex> lock(c.mutex);
        if (!prevFlipMapKey.isEmpty()) {
            auto it = c.flippedImages.find(prevFlipMapKey);
            if (it != c.flippedImages.end() && it.value().expired()) {
                c.flippedImages.erase(it);
                removeScaledForCacheKeyLocked(c, prevFlipKey);
                freed = true;
            }
        }
        if (!prevPath.isEmpty()) {
            auto it = c.sourceImages.find(prevPath);
            if (it != c.sourceImages.end() && it.value().expired()) {
                c.sourceImages.erase(it);
                if (prevSrcIsSvg) {
                    removeScaledForSvgPathLocked(c, prevPath);
                } else {
                    removeScaledForCacheKeyLocked(c, prevSrcKey);
                }
                freed = true;
            }
        }
        pruneExpiredLocked(c);
    }
    if (freed) {
        decorators::releaseTemporaryImageHeap();
    }
}

QImage NoteDecorator::displayImage() const {
    if (!m_cachedSource || m_cachedSource->image.isNull()) {
        return {};
    }
    if (!m_flipH && !m_flipV) {
        return m_cachedSource->image;
    }
    const QString key = QStringLiteral("%1|%2|%3")
                            .arg(m_imagePath)
                            .arg(m_flipH ? 1 : 0)
                            .arg(m_flipV ? 1 : 0);
    if (m_cachedFlipped && m_cachedFlippedKey == key) {
        return *m_cachedFlipped;
    }

    std::shared_ptr<const QImage> flipped;
    {
        auto &c = decoratorCaches();
        std::lock_guard<std::mutex> lock(c.mutex);
        auto it = c.flippedImages.find(key);
        if (it != c.flippedImages.end()) {
            flipped = it.value().lock();
            if (!flipped) {
                c.flippedImages.erase(it);
            }
        }
    }
    if (!flipped) {
        auto created = std::make_shared<QImage>(
            compat::mirrorImage(m_cachedSource->image, m_flipH, m_flipV));
        auto &c = decoratorCaches();
        std::lock_guard<std::mutex> lock(c.mutex);
        if (auto it = c.flippedImages.find(key); it != c.flippedImages.end()) {
            if (auto existing = it.value().lock()) {
                flipped = std::move(existing);
            }
        }
        if (!flipped) {
            flipped = std::move(created);
            c.flippedImages.insert(key, flipped);
        }
    }

    if (m_cachedFlipped) {
        releaseOwnedFlippedImage();
    }
    m_cachedFlipped = std::move(flipped);
    m_cachedFlippedKey = key;
    return *m_cachedFlipped;
}

double NoteDecorator::aspectRatio() {
    ensureImageLoaded();
    return m_aspectRatio;
}

void NoteDecorator::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    if (isVisible() && m_hasPainted &&
        event->oldSize().isValid() && !event->oldSize().isEmpty() &&
        event->oldSize() != event->size()) {
        m_liveResizePreview = true;
        m_resizeSettleTimer->start();
    }
}

void NoteDecorator::hideEvent(QHideEvent *event) {
    QWidget::hideEvent(event);
    m_resizeSettleTimer->stop();
    m_liveResizePreview = false;
    m_hasPainted = false;
}

void NoteDecorator::paintEvent(QPaintEvent *event) {
    Q_UNUSED(event);
    ensureImageLoaded();
    const QRect r = rect();
    if (r.isEmpty() || !m_cachedSource) {
        return;
    }

    const double dpr = devicePixelRatioF();
    const double dprKey = normalizeDprKey(dpr);
    const bool isSvg = m_cachedSource->isSvg();
    QImage rasterImg;
    if (!isSvg) {
        rasterImg = displayImage();
        if (rasterImg.isNull()) {
            return;
        }
    }

    QPixmap cachedOrSettled;
    if (m_liveResizePreview) {
        const QString key =
            isSvg
                ? scaledSvgKey(m_imagePath, r.width(), r.height(), dprKey, m_flipH, m_flipV)
                : scaledDisplayKey(rasterImg.cacheKey(), r.width(), r.height(), dprKey);
        if (const auto hit = lookupScaledPixmap(key)) {
            cachedOrSettled = *hit;
        }
    } else {
        cachedOrSettled = isSvg
                              ? scaledSvgPixmap(
                                    m_imagePath,
                                    m_cachedSource->svgData,
                                    r.width(),
                                    r.height(),
                                    dpr,
                                    m_flipH,
                                    m_flipV)
                              : scaledDisplayPixmap(rasterImg, r.width(), r.height(), dpr);
        if (cachedOrSettled.isNull()) {
            return;
        }
    }

    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.setOpacity(m_opacity);
    if (!cachedOrSettled.isNull()) {
        p.drawPixmap(r.topLeft(), cachedOrSettled);
    } else if (isSvg) {
        renderSvgDirect(p, m_cachedSource->svgData, r, m_flipH, m_flipV);
    } else {
        const int physW = std::max(1, static_cast<int>(std::llround(r.width() * dprKey)));
        const int physH = std::max(1, static_cast<int>(std::llround(r.height() * dprKey)));
        const QImage preview =
            (rasterImg.width() == physW && rasterImg.height() == physH)
                ? rasterImg
                : rasterImg.scaled(physW, physH, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        p.drawImage(QRectF(r), preview);
    }
    m_hasPainted = true;
}

QImage NoteDecorator::cachedSourceImage(const QString &imagePath) {
    if (imagePath.isEmpty()) {
        return {};
    }
    auto &c = decoratorCaches();
    std::lock_guard<std::mutex> lock(c.mutex);
    auto it = c.sourceImages.find(imagePath);
    if (it != c.sourceImages.end()) {
        if (auto sp = it.value().lock()) {
            return sp->image;
        }
        c.sourceImages.erase(it);
    }
    return {};
}

void NoteDecorator::evictFromCache(const QString &imagePath) {
    if (imagePath.isEmpty()) {
        return;
    }
    {
        auto &c = decoratorCaches();
        std::lock_guard<std::mutex> lock(c.mutex);

        QList<qint64> evictedKeys;
        bool wasSvg = imagePath.endsWith(QLatin1String(".svg"), Qt::CaseInsensitive);
        if (auto it = c.sourceImages.find(imagePath); it != c.sourceImages.end()) {
            if (auto sp = it.value().lock()) {
                if (sp->isSvg()) {
                    wasSvg = true;
                } else {
                    evictedKeys.append(sp->image.cacheKey());
                }
            }
            c.sourceImages.erase(it);
        }

        const QString flippedPrefix = imagePath + QLatin1Char('|');
        for (auto it = c.flippedImages.begin(); it != c.flippedImages.end();) {
            if (it.key().startsWith(flippedPrefix)) {
                if (auto sp = it.value().lock()) {
                    evictedKeys.append(sp->cacheKey());
                }
                it = c.flippedImages.erase(it);
            } else {
                ++it;
            }
        }

        if (wasSvg) {
            removeScaledForSvgPathLocked(c, imagePath);
        }
        for (const qint64 ck : evictedKeys) {
            removeScaledForCacheKeyLocked(c, ck);
        }
        pruneExpiredLocked(c);
    }
    decorators::releaseTemporaryImageHeap();
}

void NoteDecorator::clearCachesForTest() {
    auto &c = decoratorCaches();
    std::lock_guard<std::mutex> lock(c.mutex);
    c.sourceImages.clear();
    c.flippedImages.clear();
    c.scaledPixmaps.clear();
    c.scaledLruOrder.clear();
    c.scaledPixmapBytes = 0;
}

NoteDecorator::CacheStats NoteDecorator::cacheStatsForTest() {
    auto &c = decoratorCaches();
    std::lock_guard<std::mutex> lock(c.mutex);
    pruneExpiredLocked(c);
    CacheStats stats;
    stats.sourceCount = static_cast<int>(c.sourceImages.size());
    stats.flippedCount = static_cast<int>(c.flippedImages.size());
    stats.scaledCount = static_cast<int>(c.scaledPixmaps.size());
    stats.scaledBytes = c.scaledPixmapBytes;
    return stats;
}

}  // namespace washi
