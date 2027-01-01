#include "theme.h"

#include "config.h"
#include "qt_compat.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace washi::theme {

namespace {

QPalette buildDarkPalette() {
    QPalette palette;
    const std::pair<QPalette::ColorRole, const char *> activeColors[] = {
        {QPalette::Window,          "#282828"},
        {QPalette::WindowText,      "#f2f2f2"},
        {QPalette::Base,            "#1e1e1e"},
        {QPalette::AlternateBase,   "#2d2d2d"},
        {QPalette::ToolTipBase,     "#2b2b2b"},
        {QPalette::ToolTipText,     "#f2f2f2"},
        {QPalette::Text,            "#f2f2f2"},
        {QPalette::PlaceholderText, "#a8a8a8"},
        {QPalette::Button,          "#353535"},
        {QPalette::ButtonText,      "#f2f2f2"},
        {QPalette::BrightText,      "#ffffff"},
        {QPalette::Highlight,       kTextHighlightColor},
        {QPalette::HighlightedText, kTextHighlightedTextColor},
        {QPalette::Link,            "#78aeff"},
        {QPalette::LinkVisited,     "#c49bff"},
        {QPalette::Light,           "#4a4a4a"},
        {QPalette::Midlight,        "#3f3f3f"},
        {QPalette::Dark,            "#151515"},
        {QPalette::Mid,             "#2a2a2a"},
        {QPalette::Shadow,          "#0d0d0d"},
    };
    for (const auto &[role, hex] : activeColors) {
        palette.setColor(role, QColor(QLatin1String(hex)));
    }
    compat::setPaletteAccentColor(palette, QColor(QLatin1String(kFocusRingColor)));

    palette.setColor(QPalette::Inactive, QPalette::Highlight, QColor(QStringLiteral("#4a4a4a")));
    palette.setColor(QPalette::Inactive, QPalette::HighlightedText, QColor(QStringLiteral("#f2f2f2")));
    compat::setPaletteAccentColor(palette, QPalette::Inactive, QColor(QStringLiteral("#4a4a4a")));

    const std::pair<QPalette::ColorRole, const char *> disabledColors[] = {
        {QPalette::WindowText,      "#a4a4a4"},
        {QPalette::Text,            "#a4a4a4"},
        {QPalette::ButtonText,      "#a4a4a4"},
        {QPalette::PlaceholderText, "#a4a4a4"},
        {QPalette::Highlight,       "#4a4a4a"},
        {QPalette::HighlightedText, "#d0d0d0"},
        {QPalette::Link,            "#a4a4a4"},
        {QPalette::LinkVisited,     "#a4a4a4"},
    };
    for (const auto &[role, hex] : disabledColors) {
        palette.setColor(QPalette::Disabled, role, QColor(QLatin1String(hex)));
    }
    compat::setPaletteAccentColor(palette, QPalette::Disabled, QColor(QStringLiteral("#4a4a4a")));
    return palette;
}

QColor compositeOver(const QColor &color, const QColor &background) {
    const double alpha = color.alphaF();
    return QColor(
        static_cast<int>(std::llround(color.red() * alpha + background.red() * (1.0 - alpha))),
        static_cast<int>(std::llround(color.green() * alpha + background.green() * (1.0 - alpha))),
        static_cast<int>(std::llround(color.blue() * alpha + background.blue() * (1.0 - alpha))));
}

}  // namespace

QPalette darkPalette() {
    static const QPalette kTemplate = buildDarkPalette();
    return kTemplate;
}

bool isDarkPalette(const QPalette &palette) {
    return palette.color(QPalette::Window).lightness() < 128;
}

QColor noteHairlineColor(bool isDark) {
    return isDark ? QColor(255, 255, 255, kNoteDarkHairlineAlpha)
                  : QColor(0, 0, 0, kNoteLightHairlineAlpha);
}

QPalette install(QGuiApplication &app) {
    const QPalette palette = darkPalette();
    if (app.palette() != palette) {
        app.setPalette(palette);
    }
    return palette;
}

QFont installAppFont(QGuiApplication &app) {
    QFont font(app.font());
    font.setFamilies(config::fontFamilies());
    app.setFont(font);
    return font;
}

QPalette pinPalette(QWidget *widget, const QString &windowColor) {
    QPalette palette = darkPalette();
    if (!windowColor.isEmpty()) {
        palette.setColor(QPalette::Window, QColor(windowColor));
    }
    if (widget) {
        widget->setPalette(palette);
    }
    return palette;
}

double relativeLuminance(const QColor &color) {
    auto channel = [](int value) -> double {
        const double srgb = value / 255.0;
        return srgb <= 0.03928 ? (srgb / 12.92) : std::pow((srgb + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * channel(color.red()) +
           0.7152 * channel(color.green()) +
           0.0722 * channel(color.blue());
}

double contrastRatio(const QColor &first, const QColor &second) {
    const double l1 = relativeLuminance(first);
    const double l2 = relativeLuminance(second);
    const double lighter = std::max(l1, l2);
    const double darker = std::min(l1, l2);
    return (lighter + 0.05) / (darker + 0.05);
}

bool paletteIsUsable(const QPalette &palette) {
    static constexpr std::array<std::pair<QPalette::ColorRole, QPalette::ColorRole>, 4> kPairs = {{
        {QPalette::WindowText,      QPalette::Window},
        {QPalette::Text,            QPalette::Base},
        {QPalette::ButtonText,      QPalette::Button},
        {QPalette::PlaceholderText, QPalette::Base},
    }};
    for (const auto &[fgRole, bgRole] : kPairs) {
        const QColor fg = palette.color(QPalette::Active, fgRole);
        const QColor bg = palette.color(QPalette::Active, bgRole);
        if (!fg.isValid() || !bg.isValid() || fg.alpha() == 0) {
            return false;
        }
        if (contrastRatio(compositeOver(fg, bg), bg) < kMinimumUsableContrast) {
            return false;
        }
    }
    return true;
}

ThemedLabel::ThemedLabel(
    const QString &text,
    Role role,
    std::optional<double> fontSizePt,
    bool bold,
    QWidget *parent)
    : QLabel(text, parent) {
    QPalette::ColorRole fgRole = QPalette::PlaceholderText;
    switch (role) {
    case Role::Secondary:
        fgRole = QPalette::PlaceholderText;
        break;
    case Role::Link:
        fgRole = QPalette::Link;
        break;
    case Role::Error:
        fgRole = QPalette::WindowText;
        break;
    }
    setForegroundRole(fgRole);

    if (fontSizePt.has_value() || bold) {
        QFont f(font());
        if (fontSizePt.has_value()) {
            f.setPointSizeF(*fontSizePt);
        }
        if (bold) {
            f.setWeight(QFont::DemiBold);
        }
        setFont(f);
    }
}

}  // namespace washi::theme
