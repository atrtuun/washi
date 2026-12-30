#pragma once

#include <QColor>
#include <QEvent>
#include <QGuiApplication>
#include <QImage>
#include <QLibraryInfo>
#include <QPalette>
#include <QSize>
#include <QStyleHints>
#include <QVersionNumber>
#include <QtGlobal>

#include <algorithm>
#include <cmath>

#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
#include <QAccessibilityHints>
#endif

namespace washi::compat {

/// Set the QPalette::Accent role on Qt 6.6+, no-op on Qt 6.4.2 baseline.
inline void setPaletteAccentColor(
    QPalette &palette, QPalette::ColorGroup group, const QColor &color) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
    palette.setColor(group, QPalette::Accent, color);
#else
    Q_UNUSED(palette);
    Q_UNUSED(group);
    Q_UNUSED(color);
#endif
}

inline void setPaletteAccentColor(QPalette &palette, const QColor &color) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
    palette.setColor(QPalette::Accent, color);
#else
    Q_UNUSED(palette);
    Q_UNUSED(color);
#endif
}

/// Detect QEvent::DevicePixelRatioChange safely on Qt 6.4.2+ (added in Qt 6.6).
inline bool isDevicePixelRatioChangeEvent(const QEvent *event) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
    return event != nullptr && event->type() == QEvent::DevicePixelRatioChange;
#else
    Q_UNUSED(event);
    return false;
#endif
}

/// Compute physical pixmap size expected from QIconEngine::scaledPixmap().
/// Prior to Qt 6.8 (including Qt 6.4.2 baseline), QIcon::pixmap() passed
/// device-dependent (size * scale); Qt 6.8+ passes device-independent size.
inline QSize iconEnginePhysicalSize(const QSize &requestedSize, qreal scale) {
    static const bool kQt68Plus = QLibraryInfo::version() >= QVersionNumber(6, 8, 0);
    const qreal dpr = (scale > 0.0 && std::isfinite(scale)) ? scale : 1.0;
    const int w = std::max(1, requestedSize.width());
    const int h = std::max(1, requestedSize.height());
    if (kQt68Plus) {
        return QSize(
            std::max(1, static_cast<int>(std::llround(w * dpr))),
            std::max(1, static_cast<int>(std::llround(h * dpr))));
    }
    return QSize(w, h);
}

/// Flip/mirror an image without deprecation warnings on Qt 6.9+ while keeping Qt 6.4 compat.
inline QImage mirrorImage(const QImage &image, bool horizontal, bool vertical) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
    Qt::Orientations orient;
    if (horizontal) {
        orient |= Qt::Horizontal;
    }
    if (vertical) {
        orient |= Qt::Vertical;
    }
    return orient ? image.flipped(orient) : image;
#else
    return (horizontal || vertical) ? image.mirrored(horizontal, vertical) : image;
#endif
}

namespace detail {

template <typename Acc>
inline bool queryMotionPreference(const Acc *acc) {
    if constexpr (requires {
                      acc->motionPreference();
                      decltype(acc->motionPreference())::ReducedMotion;
                  }) {
        using MotionPref = decltype(acc->motionPreference());
        return acc->motionPreference() == MotionPref::ReducedMotion;
    } else {
        Q_UNUSED(acc);
        return false;
    }
}

}  // namespace detail

/// Query Qt's compositor/portal reduced-motion preference when available (Qt 6.10+/6.11+).
inline bool qtPrefersReducedMotion() {
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
    auto *hints = QGuiApplication::styleHints();
    if (!hints) {
        return false;
    }
    const auto *acc = hints->accessibility();
    if (!acc) {
        return false;
    }
    return detail::queryMotionPreference(acc);
#else
    return false;
#endif
}

}  // namespace washi::compat
