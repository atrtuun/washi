#pragma once

#include "config.h"

#include <QByteArray>
#include <QIcon>
#include <QImage>
#include <QPixmap>
#include <QRect>
#include <QScreen>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <optional>

namespace washi::utils {

QIcon createTrayIcon();
QIcon createAppIcon();
QIcon createTrayMenuIcon(
    const QString &tablerName,
    const QString &themeIconName,
    const QString &color,
    int size = 18);
bool hasInstalledSymbolicTrayIcon(const QStringList &xdgDataDirs = {});

QPixmap svgPixmap(
    const QString &name,
    const QString &color,
    int size,
    bool filled = false,
    double strokeWidth = 0.0,
    double dpr = 0.0);
QPixmap iconPixmap(
    const QString &name,
    const QString &color,
    int size,
    double strokeWidth = 0.0,
    double dpr = 0.0);

QIcon createBoldIcon(const QString &color, int size = 16, const QString &activeColor = {});
QIcon createItalicIcon(const QString &color, int size = 16, const QString &activeColor = {});
QIcon createUnderlineIcon(const QString &color, int size = 16, const QString &activeColor = {});
QIcon createStrikeIcon(const QString &color, int size = 16, const QString &activeColor = {});
QIcon createBulletListIcon(const QString &color, int size = 16, const QString &activeColor = {});
QIcon createNumberedListIcon(const QString &color, int size = 16, const QString &activeColor = {});
QIcon createChecklistIcon(const QString &color, int size = 16, const QString &activeColor = {});

QIcon createPinIcon(
    const QString &color, int size = 24, bool filled = true, const QString &activeColor = {});
QIcon createPlusIcon(const QString &color, int size = 24);
QIcon createOptionsIcon(const QString &color, int size = 24);
QIcon createCollapseIcon(const QString &color, int size = 24);
QIcon createExpandIcon(const QString &color, int size = 24);
QIcon createCloseIcon(const QString &color, int size = 24);
QIcon createNotesListIcon(const QString &color, int size = 24);
QIcon createTrashIcon(const QString &color, int size = 18, const QString &hoverColor = {});
QIcon createImageIcon(const QString &color, int size = 18, const QString &hoverColor = {});
QIcon createCheckIcon(const QString &color, int size = 18);
QIcon createSearchIcon(const QString &color, int size = 24);
QIcon createGearIcon(const QString &color, int size = 24);
QIcon createAlertIcon(const QString &color, int size = 24);
QIcon createControlIcon(
    const QString &name,
    const QString &color,
    int size = 12,
    const QString &hoverColor = {});

QPixmap appIconPixmap(int size, double dpr = 0.0);
QPixmap brandPixmap(int size, const QString &color = {}, double dpr = 0.0);
QImage downscaleImageLanczos3(const QImage &src, const QSize &targetSize);

const config::NoteTheme &getTheme(const QString &name);
bool isDarkColor(const QString &color);
QString deriveTitleFromText(const QString &plainText);

QRect availableScreenGeometry(const QScreen *screen);
QRect clampRectToAvailable(const QRect &rect, const QRect &available);

QByteArray encodeSavedGeometry(const QRect &rect);
std::optional<QRect> decodeSavedGeometry(const QByteArray &geometryData);
std::optional<QByteArray> isFutureSavedGeometry(const QByteArray &geometryData);
QScreen *screenForRect(const QRect &rect, QScreen *fallbackScreen = nullptr);
std::optional<QRect> restoreFramelessGeometry(
    QWidget *widget,
    const QByteArray &geometryData,
    int minWidth = 1,
    int minHeight = 1,
    bool clamp = true);

void clearCachesForTest();

}  // namespace washi::utils
