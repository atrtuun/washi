#pragma once

#include <QColor>
#include <QEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPaintEvent>
#include <QPainter>
#include <QPixmap>
#include <QPoint>
#include <QPointer>
#include <QPushButton>
#include <QRect>
#include <QRectF>
#include <QShowEvent>
#include <QSize>
#include <QSlider>
#include <QString>
#include <QWidget>

#include <functional>
#include <optional>

class QHideEvent;
class QStyleOptionSlider;

namespace washi::widgets {

const QString &sliderQss();

class WashiSlider : public QSlider {
    Q_OBJECT
public:
    explicit WashiSlider(QWidget *parent = nullptr);
    explicit WashiSlider(Qt::Orientation orientation, QWidget *parent = nullptr);

protected:
    void initStyleOption(QStyleOptionSlider *option) const override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void changeEvent(QEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    void init();
    int pixelPosToRangeValue(int pos) const;
    void cancelDrag();

    bool m_dragging = false;
    int m_clickOffset = 0;
};

class DprPixmapLabel : public QLabel {
    Q_OBJECT
public:
    using PixmapProvider = std::function<QPixmap(double dpr)>;

    explicit DprPixmapLabel(PixmapProvider provider, QWidget *parent = nullptr);
    explicit DprPixmapLabel(QWidget *parent = nullptr);

    void setPixmapProvider(PixmapProvider provider);
    void refreshPixmap(bool force = false);

protected:
    void showEvent(QShowEvent *event) override;
    bool event(QEvent *event) override;

private:
    PixmapProvider m_provider;
    double m_lastDpr = 0.0;
    bool m_hasPixmap = false;
};

class FloatingButton : public QPushButton {
    Q_OBJECT
public:
    enum class Tone {
        TitleBar,
        Toolbar,
        Close,
    };

    static constexpr int kTitleBarSize = 28;

    explicit FloatingButton(
        const QString &label = {},
        Tone tone = Tone::TitleBar,
        bool checkable = false,
        bool showCheckedBg = true,
        const QString &extraCss = {},
        const QString &tooltip = {},
        const QString &shortcut = {},
        const QString &hint = {},
        std::optional<QSize> preferredSize = std::nullopt,
        std::optional<int> minWidth = std::nullopt,
        bool deferStyle = false,
        QWidget *parent = nullptr);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

    bool showCheckedBg() const noexcept { return m_showCheckedBg; }
    void setShowCheckedBg(bool value);

    void clearHover();
    void setExtraCss(const QString &extraCss);
    void applyTheme(
        const QString &textColor,
        bool isDarkTheme,
        const QString &checkedColor = {});

    template <typename Container>
    static void applyThemeToAll(
        const Container &buttons,
        const QString &textColor,
        bool isDarkTheme,
        const QString &checkedColor = {}) {
        for (FloatingButton *btn : buttons) {
            if (btn) {
                btn->applyTheme(textColor, isDarkTheme, checkedColor);
            }
        }
    }

protected:
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    Tone m_tone = Tone::TitleBar;
    bool m_showCheckedBg = true;
    QString m_extraCss;
    QString m_textColor = QStringLiteral("#1a1a1a");
    bool m_isDarkTheme = false;
    QString m_checkedColor;
    std::optional<QSize> m_preferredSize;
    std::optional<int> m_minWidth;
    std::optional<QString> m_lastQss;
};

class WashiMenu : public QMenu {
    Q_OBJECT
public:
    explicit WashiMenu(QWidget *parent = nullptr);
    explicit WashiMenu(const QString &title, QWidget *parent = nullptr);

    WashiMenu *addWashiMenu(const QString &title);
    WashiMenu *addWashiMenu(const QIcon &icon, const QString &title);

    void popup(const QPoint &pos, QAction *at = nullptr);
    QAction *exec(const QPoint &pos, QAction *action = nullptr);
    QAction *exec();

protected:
    void showEvent(QShowEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

private:
    QScreen *screenForPopup(const QPoint &pos) const;
    std::pair<QPoint, int> clampedPopupTopLeft(const QPoint &pos, QAction *action = nullptr);
    static QString rowBackground(bool isActive, bool isPressed, bool isDestructive);
    static QString rowTextColor(bool enabled, bool isActive, bool isPressed, bool isDestructive);
    void paintRightAdornment(
        QPainter &painter,
        const QRect &rect,
        QAction *action,
        const QString &shortcut,
        bool enabled,
        bool isActive) const;

    QAction *m_pressedAction = nullptr;
    std::optional<QPoint> m_targetPopupPos;
};

WashiMenu *buildStandardTextMenu(QWidget *widget, const QPoint *pos = nullptr);
void installLineEditContextMenu(QLineEdit *lineEdit);

inline constexpr int kResizeCornerHintSize = 18;
inline constexpr double kResizeCornerFocusedOpacity = 0.28;
inline constexpr double kResizeCornerHoverOpacity = 0.65;

void paintResizeCornerArc(
    QPainter &painter,
    const QRectF &rect,
    const QColor &color,
    double opacity = 1.0,
    double inset = 3.5,
    double arcRadius = 4.5,
    double legLength = 4.5,
    double strokeWidth = 1.75);

class ResizeCornerHint : public QWidget {
    Q_OBJECT
public:
    explicit ResizeCornerHint(QWidget *parent = nullptr);

    void setColor(const QColor &color);
    void setFocused(bool focused);
    void setHovered(bool hovered);
    double effectiveOpacity() const;

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    void syncVisibility();

    QColor m_color{0, 0, 0};
    bool m_focused = false;
    bool m_hovered = false;
};

class RoundedHairlineOverlay : public QWidget {
    Q_OBJECT
public:
    explicit RoundedHairlineOverlay(
        QWidget *target,
        double radius,
        const QColor &color,
        QWidget *parent = nullptr);

    void setColor(const QColor &color);
    QColor color() const noexcept { return m_color; }
    double radius() const noexcept { return m_radius; }
    void syncToTarget();

protected:
    bool eventFilter(QObject *obj, QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

private:
    QPointer<QWidget> m_target;
    double m_radius = 0.0;
    QColor m_color;
};

}  // namespace washi::widgets
