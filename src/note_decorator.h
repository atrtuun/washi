#pragma once

#include <QByteArray>
#include <QHideEvent>
#include <QImage>
#include <QPaintEvent>
#include <QPixmap>
#include <QResizeEvent>
#include <QString>
#include <QTimer>
#include <QWidget>

#include <cstddef>
#include <memory>

namespace washi {

class NoteDecorator : public QWidget {
    Q_OBJECT
public:
    struct CachedSource {
        QImage image;
        QByteArray svgData;
        double aspectRatio = 1.0;

        bool isSvg() const noexcept { return !svgData.isEmpty(); }
    };

    struct CacheStats {
        int sourceCount = 0;
        int flippedCount = 0;
        int scaledCount = 0;
        std::size_t scaledBytes = 0;
    };

    static constexpr int kResizeSettleMs = 120;

    explicit NoteDecorator(
        QWidget *parent = nullptr,
        const QString &decoratorId = QStringLiteral("vases"),
        double opacity = 0.85,
        bool flipH = false,
        bool flipV = false,
        bool deferred = false);
    ~NoteDecorator() override;

    void setDecorator(const QString &decoratorId);
    void setOpacity(double opacity);
    void setFlip(bool flipH, bool flipV);
    double aspectRatio();

    bool isImageLoaded() const noexcept { return m_imageLoaded; }
    bool isLiveResizePreview() const noexcept { return m_liveResizePreview; }
    bool hasImage() const noexcept {
        return m_cachedSource &&
               (!m_cachedSource->image.isNull() || m_cachedSource->isSvg());
    }

    static QImage cachedSourceImage(const QString &imagePath);
    static void evictFromCache(const QString &imagePath);
    static void clearCachesForTest();
    static CacheStats cacheStatsForTest();

protected:
    void resizeEvent(QResizeEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

private:
    void ensureImageLoaded();
    void loadImage();
    void releaseOwnedImages();
    void releaseOwnedFlippedImage() const;
    QImage displayImage() const;

    QString m_decoratorId;
    double m_opacity = 0.85;
    bool m_flipH = false;
    bool m_flipV = false;
    std::shared_ptr<const CachedSource> m_cachedSource;
    mutable std::shared_ptr<const QImage> m_cachedFlipped;
    mutable QString m_cachedFlippedKey;
    QString m_imagePath;
    double m_aspectRatio = 1.0;
    bool m_imageLoaded = false;
    bool m_hasPainted = false;
    bool m_liveResizePreview = false;
    QTimer *m_resizeSettleTimer = nullptr;
};

}  // namespace washi
