#include "decorator_manager.h"

#include "config.h"
#include "utils.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageIOHandler>
#include <QImageReader>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>

#include <algorithm>

#if defined(__GLIBC__)
#include <malloc.h>
#endif

namespace washi::decorators {

namespace {

const QSet<QString> &validExtensions() {
    static const QSet<QString> kExts = {
        QStringLiteral("png"),
        QStringLiteral("webp"),
        QStringLiteral("jpg"),
        QStringLiteral("jpeg"),
        QStringLiteral("svg"),
    };
    return kExts;
}

QString titleCaseStem(const QString &stem) {
    QString spaced = stem;
    spaced.replace(QLatin1Char('_'), QLatin1Char(' '));
    QStringList parts = spaced.split(QLatin1Char(' '), Qt::KeepEmptyParts);
    for (QString &p : parts) {
        if (!p.isEmpty()) {
            p[0] = p[0].toUpper();
        }
    }
    return parts.join(QLatin1Char(' '));
}

struct DecodedDecoratorImage {
    QImage image;
    double aspectRatio = 1.0;
    bool wasScaled = false;
    bool hadTransform = false;
    bool decodedLarge = false;
};

DecodedDecoratorImage decodeBoundedRaster(const QString &sourcePath, int maxPx) {
    DecodedDecoratorImage result;
    QImageReader reader(sourcePath);
    reader.setAutoTransform(true);

    const QSize origSize = reader.size();
    const auto transform = reader.transformation();
    result.hadTransform = transform != QImageIOHandler::TransformationNone;
    const bool rotates90 = transform.testFlag(QImageIOHandler::TransformationRotate90);
    const QSize orientedOrigSize =
        (origSize.isValid() && rotates90) ? origSize.transposed() : origSize;

    const bool needsDownscale =
        origSize.isValid() && (origSize.width() > maxPx || origSize.height() > maxPx);
    if (needsDownscale) {
        reader.setScaledSize(origSize.scaled(maxPx, maxPx, Qt::KeepAspectRatio));
        const qint64 origPixels =
            static_cast<qint64>(origSize.width()) * static_cast<qint64>(origSize.height());
        const qint64 budgetPixels =
            static_cast<qint64>(maxPx) * static_cast<qint64>(maxPx) * 2LL;
        if (origPixels > budgetPixels) {
            result.decodedLarge = true;
        }
    }

    QImage img = reader.read();
    if (img.isNull()) {
        return result;
    }

    result.wasScaled = needsDownscale;
    if (!needsDownscale && (img.width() > maxPx || img.height() > maxPx)) {
        img = img.scaled(maxPx, maxPx, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        result.wasScaled = true;
        result.decodedLarge = true;
    }

    if (orientedOrigSize.isValid() && orientedOrigSize.height() > 0) {
        result.aspectRatio = static_cast<double>(orientedOrigSize.width()) /
                             static_cast<double>(orientedOrigSize.height());
    } else if (img.height() > 0) {
        result.aspectRatio =
            static_cast<double>(img.width()) / static_cast<double>(img.height());
    }
    result.image = std::move(img);
    return result;
}

QString customDecoratorsDirPath() {
    QString dataDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (dataDir.isEmpty()) {
        dataDir = QDir::homePath() + QStringLiteral("/.local/share/washi");
    }
    return QDir(dataDir).filePath(QStringLiteral("decorators"));
}

bool saveImageAsPngAtomically(const QImage &image, const QString &destPath) {
    QSaveFile out(destPath);
    if (!out.open(QIODevice::WriteOnly)) {
        return false;
    }
    if (!image.save(&out, "PNG")) {
        out.cancelWriting();
        return false;
    }
    return out.commit();
}

}  // namespace

QString getCustomDecoratorsDir() {
    const QString customDir = customDecoratorsDirPath();
    QDir().mkpath(customDir);
    return customDir;
}

QString getDecoratorCacheDir() {
    QString cacheDir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    if (cacheDir.isEmpty()) {
        cacheDir = QDir::homePath() + QStringLiteral("/.cache/washi");
    }
    return QDir(cacheDir).filePath(QStringLiteral("decorators"));
}

QString getDecoratorThumbnailCacheDir() {
    return QDir(getDecoratorCacheDir()).filePath(QStringLiteral("thumbs"));
}

namespace {

QString logicalSourceKey(const QFileInfo &fi) {
    const QString canonical = fi.canonicalFilePath();
    const QString resolvedPath = canonical.isEmpty() ? fi.absoluteFilePath() : canonical;

    const QString customDir = customDecoratorsDirPath();
    const QString canonicalCustom = QFileInfo(customDir).canonicalFilePath();
    const QString resolvedCustomDir =
        canonicalCustom.isEmpty() ? QDir::cleanPath(customDir) : canonicalCustom;

    // Hash custom decorators relative to decorators/ so Snap revision path
    // changes (e.g. x12 -> x13) keep cache hits and delete cleanup working.
    return (QFileInfo(resolvedPath).absolutePath() == resolvedCustomDir)
               ? QStringLiteral("custom/%1").arg(fi.fileName())
               : resolvedPath;
}

QString thumbnailSourcePrefix(const QString &sourcePath) {
    if (sourcePath.isEmpty() ||
        sourcePath.endsWith(QLatin1String(".svg"), Qt::CaseInsensitive)) {
        return {};
    }
    if (sourcePath.startsWith(QLatin1String(":/"))) {
        const QFileInfo fi(sourcePath);
        if (!fi.exists()) {
            return {};
        }
        const QString key =
            QStringLiteral("res|%1|%2|thumb_l3_v1").arg(sourcePath).arg(fi.size());
        return QString::fromLatin1(
            QCryptographicHash::hash(key.toUtf8(), QCryptographicHash::Sha256).toHex().left(20));
    }
    const QFileInfo fi(sourcePath);
    if (!fi.exists() || !fi.isFile()) {
        return {};
    }
    const QString key = QStringLiteral("%1|%2|%3|thumb_l3_v1")
                            .arg(logicalSourceKey(fi))
                            .arg(fi.size())
                            .arg(fi.lastModified().toMSecsSinceEpoch());
    return QString::fromLatin1(
        QCryptographicHash::hash(key.toUtf8(), QCryptographicHash::Sha256).toHex().left(20));
}

}  // namespace

QString cachedScaledDecoratorPath(const QString &sourcePath, int maxPx) {
    if (sourcePath.isEmpty() || maxPx <= 0 || sourcePath.startsWith(QLatin1String(":/"))) {
        return {};
    }
    const QFileInfo fi(sourcePath);
    if (!fi.exists() || !fi.isFile() ||
        fi.suffix().compare(QLatin1String("svg"), Qt::CaseInsensitive) == 0) {
        return {};
    }

    const QString key = QStringLiteral("%1|%2|%3|%4")
                            .arg(logicalSourceKey(fi))
                            .arg(fi.size())
                            .arg(fi.lastModified().toMSecsSinceEpoch())
                            .arg(maxPx);
    const QByteArray hash =
        QCryptographicHash::hash(key.toUtf8(), QCryptographicHash::Sha256).toHex().left(24);
    return QDir(getDecoratorCacheDir())
        .filePath(QString::fromLatin1(hash) + QStringLiteral(".png"));
}

QString cachedDecoratorThumbnailPath(const QString &sourcePath, int physPx) {
    if (physPx <= 0) {
        return {};
    }
    const QString prefix = thumbnailSourcePrefix(sourcePath);
    if (prefix.isEmpty()) {
        return {};
    }
    return QDir(getDecoratorThumbnailCacheDir())
        .filePath(QStringLiteral("%1_%2.png").arg(prefix).arg(physPx));
}

void releaseTemporaryImageHeap() noexcept {
#if defined(__GLIBC__)
    // Large PNG decode scratch buffers raise glibc's dynamic mmap threshold and
    // stay pinned on the brk heap unless trimmed back to the OS.
    ::malloc_trim(0);
#endif
}

QImage loadScaledDecoratorImage(
    const QString &sourcePath, int maxPx, double *outAspectRatio) {
    if (sourcePath.isEmpty() || maxPx <= 0) {
        return {};
    }

    const QString cachePath = cachedScaledDecoratorPath(sourcePath, maxPx);
    if (!cachePath.isEmpty() && QFileInfo::exists(cachePath)) {
        QImageReader cacheReader(cachePath);
        cacheReader.setAutoTransform(true);
        QImage cached = cacheReader.read();
        if (!cached.isNull()) {
            if (outAspectRatio) {
                *outAspectRatio = (cached.height() > 0)
                                      ? static_cast<double>(cached.width()) /
                                            static_cast<double>(cached.height())
                                      : 1.0;
            }
            return cached;
        }
    }

    DecodedDecoratorImage decoded = decodeBoundedRaster(sourcePath, maxPx);
    if (decoded.image.isNull()) {
        if (decoded.decodedLarge) {
            releaseTemporaryImageHeap();
        }
        return {};
    }

    if (outAspectRatio) {
        *outAspectRatio = decoded.aspectRatio;
    }

    if (decoded.wasScaled && !cachePath.isEmpty()) {
        QDir().mkpath(getDecoratorCacheDir());
        (void)saveImageAsPngAtomically(decoded.image, cachePath);
    }

    if (decoded.decodedLarge) {
        releaseTemporaryImageHeap();
    }
    return decoded.image;
}

QImage loadDecoratorThumbnailImageWithPaths(
    const QString &sourcePath,
    const QString &thumbCachePath,
    const QString &scaledCachePath,
    int physPx,
    const QImage &cachedSourceHint) {
    if (sourcePath.isEmpty() || physPx <= 0) {
        return {};
    }

    if (!thumbCachePath.isEmpty() && QFileInfo::exists(thumbCachePath)) {
        QImageReader thumbReader(thumbCachePath);
        thumbReader.setAutoTransform(true);
        QImage cachedThumb = thumbReader.read();
        if (!cachedThumb.isNull()) {
            return cachedThumb;
        }
    }

    QImage img = cachedSourceHint;
    if (img.isNull() && !scaledCachePath.isEmpty() && QFileInfo::exists(scaledCachePath)) {
        QImageReader scaledReader(scaledCachePath);
        scaledReader.setAutoTransform(true);
        img = scaledReader.read();
    }
    if (img.isNull()) {
        DecodedDecoratorImage decoded = decodeBoundedRaster(sourcePath, kMaxDecoratorCachePx);
        if (decoded.image.isNull()) {
            if (decoded.decodedLarge) {
                releaseTemporaryImageHeap();
            }
            return {};
        }
        if (decoded.wasScaled && !scaledCachePath.isEmpty()) {
            QDir().mkpath(QFileInfo(scaledCachePath).absolutePath());
            (void)saveImageAsPngAtomically(decoded.image, scaledCachePath);
        }
        if (decoded.decodedLarge) {
            releaseTemporaryImageHeap();
        }
        img = std::move(decoded.image);
    }

    if (img.isNull()) {
        return {};
    }
    const QSize targetSz = img.size().scaled(physPx, physPx, Qt::KeepAspectRatio);
    QImage thumb = utils::downscaleImageLanczos3(img, targetSz);
    if (!thumb.isNull() && !thumbCachePath.isEmpty()) {
        QDir().mkpath(QFileInfo(thumbCachePath).absolutePath());
        (void)saveImageAsPngAtomically(thumb, thumbCachePath);
    }
    return thumb;
}

QImage loadDecoratorThumbnailImage(
    const QString &sourcePath, int physPx, const QImage &cachedSourceHint) {
    const QString thumbCachePath = cachedDecoratorThumbnailPath(sourcePath, physPx);
    const QString scaledCachePath =
        cachedScaledDecoratorPath(sourcePath, kMaxDecoratorCachePx);
    return loadDecoratorThumbnailImageWithPaths(
        sourcePath, thumbCachePath, scaledCachePath, physPx, cachedSourceHint);
}

QString normalizeDecoratorId(const QString &val) {
    return config::normalizeDecoratorId(val);
}

QList<DecoratorInfo> getBuiltinDecorators() {
    QList<DecoratorInfo> out;
    for (const auto &preset : config::decoratorPresets()) {
        if (preset.id == QLatin1String("none")) {
            continue;
        }
        out.append(DecoratorInfo{
            preset.id,
            preset.name,
            preset.file,
            QStringLiteral(":/washi/assets/%1").arg(preset.file),
            false,
        });
    }
    return out;
}

QString getDecoratorImagePath(const QString &decoratorId) {
    const QString cleanId = normalizeDecoratorId(decoratorId);
    if (cleanId == QLatin1String("none") || cleanId == QLatin1String("off") ||
        cleanId.isEmpty() || cleanId == QLatin1String("None")) {
        return {};
    }

    const QString prefix = QString::fromLatin1(kCustomPrefix);
    if (cleanId.startsWith(prefix)) {
        const QString filename = cleanId.mid(prefix.size());
        const QString customPath = QDir(getCustomDecoratorsDir()).filePath(filename);
        if (QFileInfo::exists(customPath)) {
            return customPath;
        }
        return {};
    }

    QString filename;
    if (cleanId == QLatin1String("vases") || cleanId == QLatin1String("note-decorator-1")) {
        filename = QStringLiteral("note-decorator-1.png");
    } else if (cleanId == QLatin1String("autumn") || cleanId == QLatin1String("note-decorator-2")) {
        filename = QStringLiteral("note-decorator-2.png");
    } else if (cleanId == QLatin1String("lamp") || cleanId == QLatin1String("note-decorator-3")) {
        filename = QStringLiteral("note-decorator-3.png");
    }
    if (!filename.isEmpty()) {
        const QString resPath = QStringLiteral(":/washi/assets/%1").arg(filename);
        if (QFile::exists(resPath)) {
            return resPath;
        }
    }

    const QFileInfo fi(cleanId);
    if (fi.isAbsolute() && fi.exists()) {
        return cleanId;
    }
    return {};
}

QList<DecoratorInfo> listCustomDecorators() {
    const QDir dir(getCustomDecoratorsDir());
    if (!dir.exists()) {
        return {};
    }
    QFileInfoList files = dir.entryInfoList(QDir::Files | QDir::NoDotAndDotDot);
    std::sort(files.begin(), files.end(), [](const QFileInfo &a, const QFileInfo &b) {
        return a.lastModified() > b.lastModified();
    });

    QList<DecoratorInfo> items;
    for (const QFileInfo &fi : files) {
        if (!validExtensions().contains(fi.suffix().toLower())) {
            continue;
        }
        items.append(DecoratorInfo{
            QString::fromLatin1(kCustomPrefix) + fi.fileName(),
            titleCaseStem(fi.completeBaseName()),
            fi.fileName(),
            fi.absoluteFilePath(),
            true,
        });
    }
    return items;
}

QList<DecoratorInfo> listAllDecorators() {
    QList<DecoratorInfo> results = getBuiltinDecorators();
    for (DecoratorInfo &info : results) {
        info.path = getDecoratorImagePath(info.id);
    }
    results.append(listCustomDecorators());
    return results;
}

std::optional<QString> importCustomDecorator(const QString &sourceFilePath) {
    const QFileInfo src(sourceFilePath);
    if (!src.exists() || !src.isFile()) {
        return std::nullopt;
    }
    if (src.size() > 10LL * 1024LL * 1024LL) {
        return std::nullopt;
    }

    const QString suffix = src.suffix().toLower();
    const bool isSvg = (suffix == QLatin1String("svg"));

    QString safeStem;
    for (const QChar ch : src.completeBaseName()) {
        if (ch.isLetterOrNumber() || ch == QLatin1Char('-') || ch == QLatin1Char('_')) {
            safeStem.append(ch);
        }
    }
    safeStem = safeStem.trimmed();
    if (safeStem.isEmpty()) {
        safeStem = QStringLiteral("decorator");
    }

    const qint64 ts = QDateTime::currentSecsSinceEpoch();
    auto buildDest = [&](const QString &ext) {
        const QString destFilename = QStringLiteral("%1_%2%3").arg(safeStem).arg(ts).arg(ext);
        return std::pair<QString, QString>{
            destFilename,
            QDir(getCustomDecoratorsDir()).filePath(destFilename),
        };
    };

    if (isSvg) {
        QImageReader reader(src.absoluteFilePath());
        reader.setScaledSize(QSize(64, 64));
        if (reader.read().isNull()) {
            return std::nullopt;
        }
        const auto [destFilename, destPath] = buildDest(QStringLiteral(".svg"));
        if (QFileInfo::exists(destPath)) {
            QFile::remove(destPath);
        }
        if (!QFile::copy(src.absoluteFilePath(), destPath)) {
            return std::nullopt;
        }
        return QString::fromLatin1(kCustomPrefix) + destFilename;
    }

    const DecodedDecoratorImage decoded =
        decodeBoundedRaster(src.absoluteFilePath(), kMaxDecoratorCachePx);
    if (decoded.image.isNull() || decoded.image.width() <= 0 || decoded.image.height() <= 0) {
        if (decoded.decodedLarge) {
            releaseTemporaryImageHeap();
        }
        return std::nullopt;
    }

    const bool reencodePng = decoded.wasScaled || decoded.hadTransform;
    if (reencodePng) {
        const auto [destFilename, destPath] = buildDest(QStringLiteral(".png"));
        const bool ok = saveImageAsPngAtomically(decoded.image, destPath);
        if (decoded.decodedLarge) {
            releaseTemporaryImageHeap();
        }
        if (!ok) {
            return std::nullopt;
        }
        return QString::fromLatin1(kCustomPrefix) + destFilename;
    }

    const QString ext = validExtensions().contains(suffix)
                            ? (QLatin1Char('.') + suffix)
                            : QStringLiteral(".png");
    const auto [destFilename, destPath] = buildDest(ext);
    if (QFileInfo::exists(destPath)) {
        QFile::remove(destPath);
    }
    const bool copied = QFile::copy(src.absoluteFilePath(), destPath);
    if (decoded.decodedLarge) {
        releaseTemporaryImageHeap();
    }
    if (!copied) {
        return std::nullopt;
    }
    return QString::fromLatin1(kCustomPrefix) + destFilename;
}

namespace {

void pruneOrphanedDecoratorCaches() {
    const QDir cacheDir(getDecoratorCacheDir());
    const QDir customDir(customDecoratorsDirPath());
    if (cacheDir.exists()) {
        QSet<QString> validCacheNames;
        if (customDir.exists()) {
            const QFileInfoList entries =
                customDir.entryInfoList(QDir::Files | QDir::NoDotAndDotDot);
            for (const QFileInfo &entry : entries) {
                const QString cp = cachedScaledDecoratorPath(entry.absoluteFilePath());
                if (!cp.isEmpty()) {
                    validCacheNames.insert(QFileInfo(cp).fileName());
                }
            }
        }

        const QFileInfoList cachedFiles = cacheDir.entryInfoList(
            QStringList{QStringLiteral("*.png")}, QDir::Files | QDir::NoDotAndDotDot);
        for (const QFileInfo &entry : cachedFiles) {
            if (!validCacheNames.contains(entry.fileName())) {
                QFile::remove(entry.absoluteFilePath());
            }
        }
    }

    const QDir thumbDir(getDecoratorThumbnailCacheDir());
    if (thumbDir.exists()) {
        QSet<QString> validThumbPrefixes;
        if (customDir.exists()) {
            const QFileInfoList entries =
                customDir.entryInfoList(QDir::Files | QDir::NoDotAndDotDot);
            for (const QFileInfo &entry : entries) {
                const QString prefix = thumbnailSourcePrefix(entry.absoluteFilePath());
                if (!prefix.isEmpty()) {
                    validThumbPrefixes.insert(prefix);
                }
            }
        }
        for (const DecoratorInfo &builtin : getBuiltinDecorators()) {
            const QString prefix = thumbnailSourcePrefix(getDecoratorImagePath(builtin.id));
            if (!prefix.isEmpty()) {
                validThumbPrefixes.insert(prefix);
            }
        }

        const QFileInfoList thumbFiles = thumbDir.entryInfoList(
            QStringList{QStringLiteral("*.png")}, QDir::Files | QDir::NoDotAndDotDot);
        for (const QFileInfo &entry : thumbFiles) {
            const QString name = entry.fileName();
            const qsizetype sep = name.indexOf(QLatin1Char('_'));
            const QString prefix = (sep > 0) ? name.left(sep) : QString();
            if (prefix.isEmpty() || !validThumbPrefixes.contains(prefix)) {
                QFile::remove(entry.absoluteFilePath());
            }
        }
    }
}

}  // namespace

bool deleteCustomDecorator(const QString &decoratorId) {
    const QString prefix = QString::fromLatin1(kCustomPrefix);
    if (!decoratorId.startsWith(prefix)) {
        return false;
    }
    const QString filename = decoratorId.mid(prefix.size());
    const QString target = QDir(getCustomDecoratorsDir()).filePath(filename);
    const QFileInfo fi(target);
    if (fi.exists() && fi.isFile()) {
        const QString cachePath = cachedScaledDecoratorPath(target);
        if (!QFile::remove(target)) {
            return false;
        }
        if (!cachePath.isEmpty() && QFileInfo::exists(cachePath)) {
            QFile::remove(cachePath);
        }
        pruneOrphanedDecoratorCaches();
        return true;
    }
    return false;
}

}  // namespace washi::decorators
