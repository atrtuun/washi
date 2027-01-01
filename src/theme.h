#pragma once

#include <QColor>
#include <QFont>
#include <QGuiApplication>
#include <QLabel>
#include <QPalette>
#include <QString>
#include <QWidget>

#include <optional>

namespace washi::theme {

inline constexpr const char *kFocusRingColor = "#4CAF50";
inline constexpr const char *kFocusRingHoverColor = "#66BB6A";

inline constexpr const char *kTextHighlightColor = "#1c71d8";
inline constexpr const char *kTextHighlightedTextColor = "#ffffff";

inline constexpr const char *kMenuBgColor = "#2b2b2b";
inline constexpr const char *kMenuHoverColor = "#383838";
inline constexpr const char *kMenuPressedColor = "#444444";
inline constexpr const char *kMenuDividerColor = "#383838";
inline constexpr const char *kMenuBorderColor = "#404040";
inline constexpr double kWindowHairlineWidthPx = 1.0;
inline constexpr int kNoteLightHairlineAlpha = 28;
inline constexpr int kNoteDarkHairlineAlpha = 26;
inline constexpr const char *kMenuTextColor = "#ffffff";
inline constexpr const char *kMenuDisabledTextColor = "#a4a4a4";
inline constexpr const char *kMenuDangerHoverColor = "#3d2426";
inline constexpr const char *kMenuDangerPressedColor = "#4f2326";
inline constexpr const char *kMenuDangerTextColor = "#ff6b6b";
inline constexpr int kMenuIconPx = 18;

inline constexpr const char *kChromePanelColor = "#242424";
inline constexpr const char *kChromePanelBorder = "#3a3a3a";
inline constexpr double kChromePanelRadius = 12.0;

inline constexpr const char *kChromeWindowColor = "#1c1c1c";
inline constexpr const char *kChromeWindowBorder = "#303030";
inline constexpr const char *kChromeCardColor = kChromePanelColor;
inline constexpr const char *kChromeCardBorder = "#343434";
inline constexpr double kChromeCardRadius = 14.0;
inline constexpr const char *kChromeDividerColor = "#3a3a3a";

inline constexpr double kMinimumUsableContrast = 3.0;

QPalette darkPalette();
bool isDarkPalette(const QPalette &palette);
QColor noteHairlineColor(bool isDark);
QPalette install(QGuiApplication &app);
QFont installAppFont(QGuiApplication &app);
QPalette pinPalette(QWidget *widget, const QString &windowColor = {});

double relativeLuminance(const QColor &color);
double contrastRatio(const QColor &first, const QColor &second);
bool paletteIsUsable(const QPalette &palette);

class ThemedLabel : public QLabel {
    Q_OBJECT
public:
    enum class Role {
        Secondary,
        Link,
        Error,
    };

    explicit ThemedLabel(
        const QString &text = {},
        Role role = Role::Secondary,
        std::optional<double> fontSizePt = std::nullopt,
        bool bold = false,
        QWidget *parent = nullptr);
};

}  // namespace washi::theme
