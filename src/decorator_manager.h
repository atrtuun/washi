#pragma once

#include <QImage>
#include <QList>
#include <QString>

#include <optional>

namespace washi::decorators {

inline constexpr const char *kDefaultDecoratorId = "bonsai";
inline constexpr double kDefaultOpacity = 0.85;
inline constexpr const char *kCustomPrefix = "custom:";
inline constexpr int kMaxDecoratorCachePx = 800;

struct DecoratorInfo {
    QString id;
    QString name;
    QString file;
    QString path;
    bool isCustom = false;
};

QString getCustomDecoratorsDir();
QString getDecoratorCacheDir();
QString getDecoratorThumbnailCacheDir();
QString cachedScaledDecoratorPath(const QString &sourcePath, int maxPx = kMaxDecoratorCachePx);
QString cachedDecoratorThumbnailPath(const QString &sourcePath, int physPx);
void releaseTemporaryImageHeap() noexcept;
QImage loadScaledDecoratorImage(
    const QString &sourcePath,
    int maxPx = kMaxDecoratorCachePx,
    double *outAspectRatio = nullptr);
QImage loadDecoratorThumbnailImage(
    const QString &sourcePath,
    int physPx,
    const QImage &cachedSourceHint = {});
QImage loadDecoratorThumbnailImageWithPaths(
    const QString &sourcePath,
    const QString &thumbCachePath,
    const QString &scaledCachePath,
    int physPx,
    const QImage &cachedSourceHint = {});
QString normalizeDecoratorId(const QString &val);
QList<DecoratorInfo> getBuiltinDecorators();
QString getDecoratorImagePath(const QString &decoratorId);
QList<DecoratorInfo> listCustomDecorators();
QList<DecoratorInfo> listAllDecorators();
std::optional<QString> importCustomDecorator(const QString &sourceFilePath);
bool deleteCustomDecorator(const QString &decoratorId);

}  // namespace washi::decorators
