#include "widgets.h"

#include "config.h"
#include "focus_ring.h"
#include "qt_compat.h"
#include "theme.h"
#include "utils.h"

#include <QAction>
#include <QApplication>
#include <QCoreApplication>
#include <QEnterEvent>
#include <QEvent>
#include <QFont>
#include <QFontMetrics>
#include <QHideEvent>
#include <QHoverEvent>
#include <QKeySequence>
#include <QMetaObject>
#include <QMouseEvent>
#include <QPainterPath>
#include <QPen>
#include <QProxyStyle>
#include <QScreen>
#include <QStyle>
#include <QStyleOptionMenuItem>
#include <QStyleOptionSlider>
#include <QTextEdit>
#include <QWindow>

#include <algorithm>
#include <cmath>
#include <tuple>

namespace washi::widgets {

namespace {

constexpr int kMenuPadX = 12;
constexpr int kMenuPadY = 10;
constexpr int kMenuIconGap = 10;
constexpr int kMenuRightGap = 24;
constexpr int kMenuCheckPx = 16;
constexpr int kMenuArrowPx = 14;
constexpr int kMenuSeparatorHeight = 9;

std::pair<QString, QString> splitMenuText(const QString &text) {
    const int tab = text.indexOf(QLatin1Char('\t'));
    if (tab >= 0) {
        return {text.left(tab), text.mid(tab + 1)};
    }
    return {text, {}};
}

int labelWidth(const QFontMetrics &metrics, const QString &text) {
    if (text.isEmpty()) {
        return 0;
    }
    return metrics.boundingRect(QRect(), Qt::TextHideMnemonic, text).width();
}

std::tuple<bool, bool, bool> menuLayoutMetrics(const QMenu *menu) {
    bool hasIcons = false;
    bool hasCheckable = false;
    bool hasSubmenu = false;
    for (QAction *action : menu->actions()) {
        if (!action || action->isSeparator() || !action->isVisible()) {
            continue;
        }
        if (!action->icon().isNull()) {
            hasIcons = true;
        }
        if (action->isCheckable()) {
            hasCheckable = true;
        }
        if (action->menu() != nullptr) {
            hasSubmenu = true;
        }
    }
    return {hasIcons, hasCheckable, hasSubmenu};
}

class WashiMenuStyle : public QProxyStyle {
public:
    explicit WashiMenuStyle(QObject *parent = nullptr) : QProxyStyle() {
        setParent(parent);
    }

    int pixelMetric(
        PixelMetric metric,
        const QStyleOption *option = nullptr,
        const QWidget *widget = nullptr) const override {
        switch (metric) {
        case PM_MenuPanelWidth:
        case PM_MenuHMargin:
        case PM_MenuVMargin:
        case PM_MenuDesktopFrameWidth:
        case PM_MenuBarHMargin:
        case PM_MenuBarVMargin:
        case PM_SubMenuOverlap:
            return 0;
        case PM_SmallIconSize:
            return theme::kMenuIconPx;
        default:
            return QProxyStyle::pixelMetric(metric, option, widget);
        }
    }

    QSize sizeFromContents(
        ContentsType contentsType,
        const QStyleOption *option,
        const QSize &contentsSize,
        const QWidget *widget = nullptr) const override {
        if (contentsType != CT_MenuItem) {
            return QProxyStyle::sizeFromContents(contentsType, option, contentsSize, widget);
        }
        const auto *mi = qstyleoption_cast<const QStyleOptionMenuItem *>(option);
        if (!mi) {
            return QProxyStyle::sizeFromContents(contentsType, option, contentsSize, widget);
        }
        if (mi->menuItemType == QStyleOptionMenuItem::Separator) {
            return QSize(std::max(1, contentsSize.width()), kMenuSeparatorHeight);
        }

        const QFontMetrics &metrics = mi->fontMetrics;
        const auto [label, shortcut] = splitMenuText(mi->text);
        const int labelW = labelWidth(metrics, label);

        bool hasIcons = !mi->icon.isNull();
        bool hasCheckable = mi->menuHasCheckableItems;
        bool hasSubmenu = (mi->menuItemType == QStyleOptionMenuItem::SubMenu);
        if (const auto *menu = qobject_cast<const QMenu *>(widget)) {
            std::tie(hasIcons, hasCheckable, hasSubmenu) = menuLayoutMetrics(menu);
        }

        const int iconPart = hasIcons ? (theme::kMenuIconPx + kMenuIconGap) : 0;
        int rightW = 0;
        if (!shortcut.isEmpty()) {
            rightW = kMenuRightGap + metrics.horizontalAdvance(shortcut);
        } else if (mi->menuItemType == QStyleOptionMenuItem::SubMenu || hasSubmenu) {
            rightW = kMenuRightGap + kMenuArrowPx;
        } else if (hasCheckable) {
            rightW = kMenuRightGap + kMenuCheckPx;
        }

        const int width = kMenuPadX + iconPart + labelW + rightW + kMenuPadX;
        const int height = std::max(theme::kMenuIconPx, metrics.height()) + 2 * kMenuPadY;
        return QSize(width, height);
    }
};

WashiMenuStyle *getMenuStyle() {
    static QApplication *s_app = nullptr;
    static WashiMenuStyle *s_style = nullptr;
    QApplication *app = qobject_cast<QApplication *>(QCoreApplication::instance());
    if (s_style && s_app == app) {
        return s_style;
    }
    s_app = app;
    s_style = new WashiMenuStyle(app);
    return s_style;
}

QRect menuSafeBounds(const QRect &bounds, const QSize &size, int margin = config::kMenuEdgeMarginPx) {
    if (bounds.isEmpty()) {
        return bounds;
    }
    const int mx = std::min(margin, std::max(0, (bounds.width() - size.width()) / 2));
    const int my = std::min(margin, std::max(0, (bounds.height() - size.height()) / 2));
    return bounds.adjusted(mx, my, -mx, -my);
}

QString iconNameForStandardAction(const QAction *action) {
    const QString obj = action->objectName();
    if (obj == QLatin1String("edit-undo")) return QStringLiteral("arrow-back-up");
    if (obj == QLatin1String("edit-redo")) return QStringLiteral("arrow-forward-up");
    if (obj == QLatin1String("edit-cut")) return QStringLiteral("scissors");
    if (obj == QLatin1String("edit-copy")) return QStringLiteral("copy");
    if (obj == QLatin1String("edit-paste")) return QStringLiteral("clipboard");
    if (obj == QLatin1String("edit-paste-plain")) return QStringLiteral("clipboard-text");
    if (obj == QLatin1String("edit-delete")) return QStringLiteral("trash");
    if (obj == QLatin1String("select-all")) return QStringLiteral("select-all");

    auto [label, _] = splitMenuText(action->text());
    label.remove(QLatin1Char('&'));
    const QString clean = label.trimmed().toLower();
    if (clean == QLatin1String("undo")) return QStringLiteral("arrow-back-up");
    if (clean == QLatin1String("redo")) return QStringLiteral("arrow-forward-up");
    if (clean == QLatin1String("cut")) return QStringLiteral("scissors");
    if (clean == QLatin1String("copy")) return QStringLiteral("copy");
    if (clean == QLatin1String("paste")) return QStringLiteral("clipboard");
    if (clean == QLatin1String("paste as plain text")) return QStringLiteral("clipboard-text");
    if (clean == QLatin1String("delete")) return QStringLiteral("trash");
    if (clean == QLatin1String("select all")) return QStringLiteral("select-all");
    return {};
}

bool isPasteAction(const QAction *action) {
    if (action->objectName() == QLatin1String("edit-paste")) {
        return true;
    }
    auto [label, _] = splitMenuText(action->text());
    label.remove(QLatin1Char('&'));
    return label.trimmed().toLower() == QLatin1String("paste");
}

class LineEditContextMenuFilter : public QObject {
public:
    explicit LineEditContextMenuFilter(QObject *parent = nullptr) : QObject(parent) {}

protected:
    bool eventFilter(QObject *obj, QEvent *event) override {
        if (event->type() == QEvent::ContextMenu) {
            if (auto *lineEdit = qobject_cast<QLineEdit *>(obj)) {
                auto *cme = static_cast<QContextMenuEvent *>(event);
                WashiMenu *menu = buildStandardTextMenu(lineEdit);
                menu->exec(cme->globalPos());
                menu->deleteLater();
                return true;
            }
        }
        return QObject::eventFilter(obj, event);
    }
};

}  // namespace

const QString &sliderQss() {
    static const QString kQss = QStringLiteral(
        "QSlider {\n"
        "    min-height: 18px;\n"
        "}\n"
        "QSlider::groove:horizontal {\n"
        "    height: 4px;\n"
        "    background: #3a3a3a;\n"
        "    border-radius: 2px;\n"
        "}\n"
        "QSlider::sub-page:horizontal {\n"
        "    background: #4CAF50;\n"
        "    border-radius: 2px;\n"
        "}\n"
        "QSlider::add-page:horizontal {\n"
        "    background: #3a3a3a;\n"
        "    border-radius: 2px;\n"
        "}\n"
        "QSlider::handle:horizontal {\n"
        "    width: 12px;\n"
        "    height: 12px;\n"
        "    margin: -5px 0px;\n"
        "    border: 1px solid #1e1e1e;\n"
        "    border-radius: 7px;\n"
        "    background: #e0e0e0;\n"
        "}\n"
        "QSlider::handle:horizontal:hover {\n"
        "    background: #ffffff;\n"
        "}\n"
        "QSlider::handle:horizontal:pressed {\n"
        "    background: #4CAF50;\n"
        "}\n"
        "QSlider[%1=\"true\"]::handle:horizontal:focus {\n"
        "    background: #ffffff;\n"
        "    border: 2px solid %2;\n"
        "}\n"
        "QSlider[%1=\"true\"]::handle:horizontal:focus:hover {\n"
        "    border-color: %3;\n"
        "}\n"
        "QSlider::groove:horizontal:disabled,\n"
        "QSlider::add-page:horizontal:disabled {\n"
        "    background: #333333;\n"
        "}\n"
        "QSlider::sub-page:horizontal:disabled {\n"
        "    background: #4a4a4a;\n"
        "}\n"
        "QSlider::handle:horizontal:disabled {\n"
        "    background: #757575;\n"
        "    border: 1px solid #2b2b2b;\n"
        "}\n")
                                    .arg(QLatin1String(focus_ring::kKeyboardFocusProperty),
                                         QLatin1String(theme::kFocusRingColor),
                                         QLatin1String(theme::kFocusRingHoverColor));
    return kQss;
}

// ---- WashiSlider ----

WashiSlider::WashiSlider(QWidget *parent) : QSlider(parent) {
    init();
}

WashiSlider::WashiSlider(Qt::Orientation orientation, QWidget *parent)
    : QSlider(orientation, parent) {
    init();
}

void WashiSlider::init() {
    setCursor(Qt::PointingHandCursor);
    setStyleSheet(sliderQss());
}

void WashiSlider::initStyleOption(QStyleOptionSlider *option) const {
    QSlider::initStyleOption(option);
    if (option && m_dragging) {
        option->activeSubControls = QStyle::SC_SliderHandle;
        option->state |= QStyle::State_Sunken;
    }
}

int WashiSlider::pixelPosToRangeValue(int pos) const {
    QStyleOptionSlider opt;
    initStyleOption(&opt);
    const QRect gr = style()->subControlRect(QStyle::CC_Slider, &opt, QStyle::SC_SliderGroove, this);
    const QRect sr = style()->subControlRect(QStyle::CC_Slider, &opt, QStyle::SC_SliderHandle, this);

    int sliderMin = 0;
    int sliderMax = 0;
    if (orientation() == Qt::Horizontal) {
        const int sliderLength = sr.width();
        sliderMin = gr.x();
        sliderMax = gr.right() - sliderLength + 1;
    } else {
        const int sliderLength = sr.height();
        sliderMin = gr.y();
        sliderMax = gr.bottom() - sliderLength + 1;
    }

    const int span = sliderMax - sliderMin;
    if (span <= 0) {
        return minimum();
    }
    return QStyle::sliderValueFromPosition(
        minimum(), maximum(), pos - sliderMin, span, opt.upsideDown);
}

void WashiSlider::mousePressEvent(QMouseEvent *event) {
    if (event->button() != Qt::LeftButton) {
        QSlider::mousePressEvent(event);
        return;
    }
    if (minimum() >= maximum()) {
        event->accept();
        return;
    }

    QStyleOptionSlider opt;
    initStyleOption(&opt);
    const QRect sr = style()->subControlRect(QStyle::CC_Slider, &opt, QStyle::SC_SliderHandle, this);
    const QPoint pos = event->position().toPoint();
    const bool horizontal = (orientation() == Qt::Horizontal);
    const bool onHandle =
        sr.isValid() &&
        (horizontal ? (pos.x() >= sr.left() && pos.x() <= sr.right())
                    : (pos.y() >= sr.top() && pos.y() <= sr.bottom()));
    const int axisPos = horizontal ? pos.x() : pos.y();

    m_dragging = true;
    if (onHandle) {
        m_clickOffset = axisPos - (horizontal ? sr.left() : sr.top());
        setSliderDown(true);
    } else {
        const QPoint centerOffset = sr.isValid() ? (sr.center() - sr.topLeft()) : QPoint(0, 0);
        m_clickOffset = horizontal ? centerOffset.x() : centerOffset.y();
        setSliderDown(true);
        setSliderPosition(pixelPosToRangeValue(axisPos - m_clickOffset));
    }
    update();
    event->accept();
}

void WashiSlider::mouseMoveEvent(QMouseEvent *event) {
    if (m_dragging) {
        if (!(event->buttons() & Qt::LeftButton)) {
            cancelDrag();
            event->accept();
            return;
        }
        const QPoint pos = event->position().toPoint();
        const int axisPos = (orientation() == Qt::Horizontal) ? pos.x() : pos.y();
        setSliderPosition(pixelPosToRangeValue(axisPos - m_clickOffset));
        event->accept();
        return;
    }
    QSlider::mouseMoveEvent(event);
}

void WashiSlider::mouseReleaseEvent(QMouseEvent *event) {
    if (m_dragging && event->button() == Qt::LeftButton) {
        m_dragging = false;
        m_clickOffset = 0;
        setSliderDown(false);
        if (rect().contains(event->position().toPoint())) {
            QHoverEvent hoverEvt(
                QEvent::HoverMove,
                event->position(),
                event->globalPosition(),
                event->position());
            QSlider::event(&hoverEvt);
        }
        update();
        event->accept();
        return;
    }
    QSlider::mouseReleaseEvent(event);
}

void WashiSlider::changeEvent(QEvent *event) {
    QSlider::changeEvent(event);
    if (event && event->type() == QEvent::EnabledChange && !isEnabled()) {
        cancelDrag();
    }
}

void WashiSlider::hideEvent(QHideEvent *event) {
    cancelDrag();
    QSlider::hideEvent(event);
}

void WashiSlider::cancelDrag() {
    if (!m_dragging && !isSliderDown()) {
        return;
    }
    m_dragging = false;
    m_clickOffset = 0;
    if (isSliderDown()) {
        setSliderDown(false);
    }
    update();
}

// ---- DprPixmapLabel ----

DprPixmapLabel::DprPixmapLabel(PixmapProvider provider, QWidget *parent)
    : QLabel(parent), m_provider(std::move(provider)) {
    refreshPixmap(true);
}

DprPixmapLabel::DprPixmapLabel(QWidget *parent) : QLabel(parent) {}

void DprPixmapLabel::setPixmapProvider(PixmapProvider provider) {
    m_provider = std::move(provider);
    m_hasPixmap = false;
    refreshPixmap(true);
}

void DprPixmapLabel::refreshPixmap(bool force) {
    if (!m_provider) {
        return;
    }
    const double curDpr =
        std::round(std::clamp(static_cast<double>(devicePixelRatioF()), 1.0, 4.0) * 1000.0) /
        1000.0;
    if (!force && m_hasPixmap && std::abs(curDpr - m_lastDpr) <= 0.001) {
        return;
    }
    m_lastDpr = curDpr;
    m_hasPixmap = true;
    setPixmap(m_provider(curDpr));
}

void DprPixmapLabel::showEvent(QShowEvent *event) {
    QLabel::showEvent(event);
    refreshPixmap(false);
}

bool DprPixmapLabel::event(QEvent *event) {
    if (compat::isDevicePixelRatioChangeEvent(event)) {
        refreshPixmap(true);
    }
    return QLabel::event(event);
}

// ---- FloatingButton ----

FloatingButton::FloatingButton(
    const QString &label,
    Tone tone,
    bool checkable,
    bool showCheckedBg,
    const QString &extraCss,
    const QString &tooltip,
    const QString &shortcut,
    const QString &hint,
    std::optional<QSize> preferredSize,
    std::optional<int> minWidth,
    bool deferStyle,
    QWidget *parent)
    : QPushButton(label, parent),
      m_tone(tone),
      m_showCheckedBg(showCheckedBg),
      m_extraCss(extraCss),
      m_preferredSize(preferredSize),
      m_minWidth(minWidth) {
    setFocusPolicy(Qt::NoFocus);
    setCheckable(checkable);
    if (!tooltip.isEmpty()) {
        setAccessibleName(tooltip);
        QString visible = tooltip;
        if (!shortcut.isEmpty()) {
            visible = QStringLiteral("%1 (%2)").arg(visible, shortcut);
        }
        if (!hint.isEmpty()) {
            visible = QStringLiteral("%1 — %2").arg(visible, hint);
        }
        setToolTip(visible);
    }
    if (tone == Tone::TitleBar || tone == Tone::Close) {
        setFixedSize(kTitleBarSize, kTitleBarSize);
    }
    if (!deferStyle) {
        applyTheme(m_textColor, m_isDarkTheme);
    }
}

QSize FloatingButton::sizeHint() const {
    if (m_preferredSize.has_value()) {
        return *m_preferredSize;
    }
    return QPushButton::sizeHint();
}

QSize FloatingButton::minimumSizeHint() const {
    if (m_minWidth.has_value() && m_preferredSize.has_value()) {
        return QSize(*m_minWidth, m_preferredSize->height());
    }
    return QPushButton::minimumSizeHint();
}

void FloatingButton::setShowCheckedBg(bool value) {
    m_showCheckedBg = value;
    applyTheme(m_textColor, m_isDarkTheme);
}

void FloatingButton::enterEvent(QEnterEvent *event) {
    QPushButton::enterEvent(event);
    if (m_tone == Tone::Close && !icon().isNull()) {
        const int sz = iconSize().width() > 0 ? iconSize().width() : 16;
        setIcon(utils::createCloseIcon(QStringLiteral("#ffffff"), sz));
    }
}

void FloatingButton::leaveEvent(QEvent *event) {
    QPushButton::leaveEvent(event);
    if (m_tone == Tone::Close && !icon().isNull()) {
        const int sz = iconSize().width() > 0 ? iconSize().width() : 16;
        setIcon(utils::createCloseIcon(m_textColor, sz));
    }
}

void FloatingButton::clearHover() {
    setAttribute(Qt::WA_UnderMouse, false);
    if (QCoreApplication::instance()) {
        QEvent leaveEvt(QEvent::Leave);
        QCoreApplication::sendEvent(this, &leaveEvt);
        QHoverEvent hoverLeave(
            QEvent::HoverLeave, QPointF(-1, -1), QPointF(-1, -1), QPointF(0, 0));
        QCoreApplication::sendEvent(this, &hoverLeave);
    }
    update();
}

void FloatingButton::setExtraCss(const QString &extraCss) {
    m_extraCss = extraCss;
}

void FloatingButton::applyTheme(
    const QString &textColor,
    bool isDarkTheme,
    const QString &checkedColor) {
    m_textColor = textColor;
    m_isDarkTheme = isDarkTheme;
    if (!checkedColor.isEmpty()) {
        m_checkedColor = checkedColor;
    }

    const char *idle = "transparent";
    const char *hover = isDarkTheme ? "rgba(255, 255, 255, 0.12)" : "rgba(0, 0, 0, 0.08)";
    const char *pressed = isDarkTheme ? "rgba(255, 255, 255, 0.22)" : "rgba(0, 0, 0, 0.16)";
    const char *checked = isDarkTheme ? "rgba(255, 255, 255, 0.18)" : "rgba(0, 0, 0, 0.12)";

    const int radius = (m_tone == Tone::Toolbar)
                           ? 0
                           : std::max(3, std::min(8, static_cast<int>(std::llround(height() * 0.18))));

    QString hoverBg;
    QString pressedBg;
    QString hoverColor;
    if (m_tone == Tone::Close) {
        hoverBg = QStringLiteral("rgba(232, 17, 35, 0.90)");
        pressedBg = QStringLiteral("#c42b1c");
        hoverColor = QStringLiteral("#ffffff");
    } else {
        hoverBg = QLatin1String(hover);
        pressedBg = QLatin1String(pressed);
        hoverColor = textColor;
    }

    const QString checkedBg =
        (m_tone == Tone::Toolbar || !m_showCheckedBg) ? QStringLiteral("transparent")
                                                      : QString::fromLatin1(checked);
    const QString activeColor =
        !m_checkedColor.isEmpty()
            ? m_checkedColor
            : (m_tone == Tone::Toolbar ? textColor : hoverColor);

    QColor qc(textColor);
    qc.setAlphaF(0.35);
    const QString disabledColor = qc.name(QColor::HexArgb);

    const QString qss = QStringLiteral(
        "QPushButton {\n"
        "    background-color: %1;\n"
        "    border: none;\n"
        "    border-radius: %2px;\n"
        "    padding: 0px;\n"
        "    margin: 0px;\n"
        "    color: %3;\n"
        "    %4\n"
        "}\n"
        "QPushButton:hover {\n"
        "    background-color: %5;\n"
        "    color: %6;\n"
        "}\n"
        "QPushButton:pressed {\n"
        "    background-color: %7;\n"
        "    color: %6;\n"
        "}\n"
        "QPushButton:checked {\n"
        "    background-color: %8;\n"
        "    color: %9;\n"
        "}\n"
        "QPushButton:checked:hover {\n"
        "    background-color: %5;\n"
        "    color: %9;\n"
        "}\n"
        "QPushButton:checked:pressed {\n"
        "    background-color: %7;\n"
        "    color: %9;\n"
        "}\n"
        "QPushButton:disabled {\n"
        "    background-color: transparent;\n"
        "    color: %10;\n"
        "}\n")
                            .arg(QLatin1String(idle))
                            .arg(radius)
                            .arg(textColor, m_extraCss, hoverBg, hoverColor, pressedBg, checkedBg,
                                 activeColor, disabledColor);

    if (!m_lastQss.has_value() || *m_lastQss != qss) {
        m_lastQss = qss;
        setStyleSheet(qss);
    }
}

// ---- WashiMenu ----

WashiMenu::WashiMenu(QWidget *parent) : WashiMenu({}, parent) {}

WashiMenu::WashiMenu(const QString &title, QWidget *parent) : QMenu(title, parent) {
    setWindowFlags(windowFlags() | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint);
    setAttribute(Qt::WA_TranslucentBackground, true);
    setMouseTracking(true);
    setStyle(getMenuStyle());

    QFont f(font());
    f.setPointSizeF(10.0);
    f.setWeight(QFont::Medium);
    setFont(f);
}

WashiMenu *WashiMenu::addWashiMenu(const QString &title) {
    auto *sub = new WashiMenu(title, this);
    QMenu::addMenu(sub);
    return sub;
}

WashiMenu *WashiMenu::addWashiMenu(const QIcon &icon, const QString &title) {
    auto *sub = new WashiMenu(title, this);
    sub->setIcon(icon);
    QMenu::addMenu(sub);
    return sub;
}

QScreen *WashiMenu::screenForPopup(const QPoint &pos) const {
    QScreen *screen = QApplication::screenAt(pos);
    if (!screen) {
        if (QWidget *parent = parentWidget(); parent && parent->windowHandle()) {
            screen = parent->windowHandle()->screen();
        }
    }
    if (!screen) {
        screen = QApplication::primaryScreen();
    }
    return screen;
}

std::pair<QPoint, int> WashiMenu::clampedPopupTopLeft(const QPoint &pos, QAction *action) {
    const QRect bounds = utils::availableScreenGeometry(screenForPopup(pos));
    if (bounds.isEmpty()) {
        return {pos, 0};
    }
    ensurePolished();
    const QSize sz = sizeHint();
    if (sz.isEmpty()) {
        return {pos, 0};
    }
    const QRect safe = menuSafeBounds(bounds, sz);
    int actionTop = 0;
    if (action) {
        const QRect ar = actionGeometry(action);
        if (!ar.isEmpty()) {
            actionTop = ar.top();
        }
    }
    const int x = pos.x();
    const int y = pos.y() - actionTop;
    const int maxX = safe.left() + std::max(0, safe.width() - sz.width());
    const int maxY = safe.top() + std::max(0, safe.height() - sz.height());
    return {
        QPoint(std::max(safe.left(), std::min(x, maxX)),
               std::max(safe.top(), std::min(y, maxY))),
        actionTop,
    };
}

void WashiMenu::popup(const QPoint &pos, QAction *at) {
    const auto [target, actionTop] = clampedPopupTopLeft(pos, at);
    m_targetPopupPos = target;
    QMenu::popup(QPoint(target.x(), target.y() + actionTop), at);
}

QAction *WashiMenu::exec(const QPoint &pos, QAction *action) {
    const auto [target, actionTop] = clampedPopupTopLeft(pos, action);
    m_targetPopupPos = target;
    QAction *res = QMenu::exec(QPoint(target.x(), target.y() + actionTop), action);
    m_targetPopupPos.reset();
    return res;
}

QAction *WashiMenu::exec() {
    return QMenu::exec();
}

void WashiMenu::showEvent(QShowEvent *event) {
    QMenu::showEvent(event);
    const auto target = m_targetPopupPos;
    m_targetPopupPos.reset();
    if (target.has_value()) {
        if (pos() != *target) {
            move(*target);
        }
        return;
    }
    const QRect bounds = utils::availableScreenGeometry(screenForPopup(pos()));
    if (bounds.isEmpty()) {
        return;
    }
    const QRect rect = geometry();
    const QRect safe = menuSafeBounds(bounds, rect.size());
    if (!safe.contains(rect)) {
        const int maxX = safe.left() + std::max(0, safe.width() - rect.width());
        const int maxY = safe.top() + std::max(0, safe.height() - rect.height());
        const QPoint clamped(
            std::max(safe.left(), std::min(rect.x(), maxX)),
            std::max(safe.top(), std::min(rect.y(), maxY)));
        if (clamped != pos()) {
            move(clamped);
        }
    }
}

void WashiMenu::mousePressEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton) {
        QAction *action = actionAt(event->pos());
        if (action && action->isEnabled() && !action->isSeparator()) {
            m_pressedAction = action;
            update();
        }
    }
    QMenu::mousePressEvent(event);
}

void WashiMenu::mouseReleaseEvent(QMouseEvent *event) {
    if (m_pressedAction) {
        m_pressedAction = nullptr;
        update();
    }
    QMenu::mouseReleaseEvent(event);
}

void WashiMenu::leaveEvent(QEvent *event) {
    if (m_pressedAction) {
        m_pressedAction = nullptr;
        update();
    }
    QMenu::leaveEvent(event);
}

void WashiMenu::hideEvent(QHideEvent *event) {
    m_pressedAction = nullptr;
    m_targetPopupPos.reset();
    QMenu::hideEvent(event);
}

QString WashiMenu::rowBackground(bool isActive, bool isPressed, bool isDestructive) {
    if (isDestructive) {
        if (isPressed) return QString::fromLatin1(theme::kMenuDangerPressedColor);
        if (isActive) return QString::fromLatin1(theme::kMenuDangerHoverColor);
        return {};
    }
    if (isPressed) return QString::fromLatin1(theme::kMenuPressedColor);
    if (isActive) return QString::fromLatin1(theme::kMenuHoverColor);
    return {};
}

QString WashiMenu::rowTextColor(
    bool enabled, bool isActive, bool isPressed, bool isDestructive) {
    if (!enabled) {
        return QString::fromLatin1(theme::kMenuDisabledTextColor);
    }
    if (isDestructive && (isActive || isPressed)) {
        return QString::fromLatin1(theme::kMenuDangerTextColor);
    }
    return QString::fromLatin1(theme::kMenuTextColor);
}

void WashiMenu::paintRightAdornment(
    QPainter &painter,
    const QRect &rect,
    QAction *action,
    const QString &shortcut,
    bool enabled,
    bool isActive) const {
    const double dpr = devicePixelRatioF();
    if (action->menu() != nullptr) {
        const QString arrowColor = QString::fromLatin1(
            enabled ? theme::kMenuTextColor : theme::kMenuDisabledTextColor);
        const QPixmap arrowPm =
            utils::iconPixmap(QStringLiteral("chevron-right"), arrowColor, kMenuArrowPx, 0.0, dpr);
        const int ax = rect.right() - kMenuPadX - kMenuArrowPx + 1;
        const int ay = rect.top() + (rect.height() - kMenuArrowPx) / 2;
        painter.drawPixmap(ax, ay, arrowPm);
        return;
    }
    if (action->isCheckable() && action->isChecked()) {
        const QString checkColor = QString::fromLatin1(
            enabled ? theme::kFocusRingColor : theme::kMenuDisabledTextColor);
        const QPixmap checkPm =
            utils::iconPixmap(QStringLiteral("check"), checkColor, kMenuCheckPx, 0.0, dpr);
        const int cx = rect.right() - kMenuPadX - kMenuCheckPx + 1;
        const int cy = rect.top() + (rect.height() - kMenuCheckPx) / 2;
        painter.drawPixmap(cx, cy, checkPm);
        return;
    }
    if (!shortcut.isEmpty()) {
        const QString scColor =
            (enabled && isActive) ? QStringLiteral("#d0d0d0")
                                  : QString::fromLatin1(theme::kMenuDisabledTextColor);
        painter.setPen(QColor(scColor));
        painter.drawText(
            rect.adjusted(kMenuPadX, 0, -kMenuPadX, 0),
            Qt::AlignVCenter | Qt::AlignRight,
            shortcut);
    }
}

void WashiMenu::paintEvent(QPaintEvent *event) {
    Q_UNUSED(event);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);

    QPainterPath clipPath;
    clipPath.addRoundedRect(
        QRectF(rect()), config::kCornerRadiusPx, config::kCornerRadiusPx);
    painter.setClipPath(clipPath);
    painter.fillRect(rect(), QColor(QLatin1String(theme::kMenuBgColor)));

    const auto [hasIcons, _hc, _hs] = menuLayoutMetrics(this);
    const int textXOffset = kMenuPadX + (hasIcons ? (theme::kMenuIconPx + kMenuIconGap) : 0);
    QAction *active = activeAction();

    for (QAction *action : actions()) {
        if (!action || !action->isVisible()) {
            continue;
        }
        const QRect r = actionGeometry(action);
        if (r.isEmpty()) {
            continue;
        }
        if (action->isSeparator()) {
            const double y = r.center().y() + 0.5;
            painter.setPen(QPen(QColor(QLatin1String(theme::kMenuDividerColor)), 1));
            painter.drawLine(QPointF(0.0, y), QPointF(static_cast<double>(width()), y));
            continue;
        }

        const bool enabled = action->isEnabled();
        const bool isActive = enabled && (action == active);
        const bool isPressed = enabled && isActive && (action == m_pressedAction);
        const bool isDestructive = action->property("washiDestructive").toBool();

        const QString rowBg = rowBackground(isActive, isPressed, isDestructive);
        if (!rowBg.isEmpty()) {
            painter.fillRect(r, QColor(rowBg));
        }

        const QString fgHex = rowTextColor(enabled, isActive, isPressed, isDestructive);
        const QIcon icon = action->icon();
        if (!icon.isNull()) {
            const QIcon::Mode mode =
                !enabled ? QIcon::Disabled
                         : ((isActive || isPressed) ? QIcon::Active : QIcon::Normal);
            const int iconY = r.top() + (r.height() - theme::kMenuIconPx) / 2;
            icon.paint(
                &painter,
                QRect(r.left() + kMenuPadX, iconY, theme::kMenuIconPx, theme::kMenuIconPx),
                Qt::AlignCenter,
                mode);
        }

        auto [label, shortcut] = splitMenuText(action->text());
        if (shortcut.isEmpty() && !action->shortcut().isEmpty()) {
            shortcut = action->shortcut().toString(QKeySequence::NativeText);
        }

        painter.setFont(font());
        painter.setPen(QColor(fgHex));
        painter.drawText(
            r.adjusted(textXOffset, 0, -kMenuPadX, 0),
            Qt::AlignVCenter | Qt::AlignLeft | Qt::TextHideMnemonic,
            label);

        paintRightAdornment(painter, r, action, shortcut, enabled, isActive);
    }

    painter.setClipping(false);
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(
        QColor(QLatin1String(theme::kMenuBorderColor)),
        theme::kWindowHairlineWidthPx));
    const double half = theme::kWindowHairlineWidthPx * 0.5;
    const double r = std::max(0.0, static_cast<double>(config::kCornerRadiusPx) - half);
    painter.drawRoundedRect(
        QRectF(rect()).adjusted(half, half, -half, -half), r, r);
}

WashiMenu *buildStandardTextMenu(QWidget *widget, const QPoint *pos) {
    QMenu *stdMenu = nullptr;
    auto *te = qobject_cast<QTextEdit *>(widget);
    auto *le = qobject_cast<QLineEdit *>(widget);
    if (te) {
        stdMenu = pos ? te->createStandardContextMenu(*pos) : te->createStandardContextMenu();
    } else if (le) {
        stdMenu = le->createStandardContextMenu();
    }
    auto *menu = new WashiMenu(widget);
    if (!stdMenu) {
        return menu;
    }

    const QMetaObject *mo = widget->metaObject();
    const bool hasPastePlain =
        (te != nullptr && te->acceptRichText() && mo->indexOfMethod("pastePlainText()") >= 0);

    bool insertedPastePlain = false;
    const QList<QAction *> stdActions = stdMenu->actions();
    for (QAction *action : stdActions) {
        stdMenu->removeAction(action);
        action->setParent(menu);
        if (!action->isSeparator() && action->icon().isNull()) {
            const QString iconName = iconNameForStandardAction(action);
            if (!iconName.isEmpty()) {
                action->setIcon(utils::createControlIcon(
                    iconName, QString::fromLatin1(theme::kMenuTextColor), theme::kMenuIconPx));
            }
        }
        menu->addAction(action);

        if (hasPastePlain && !insertedPastePlain && isPasteAction(action)) {
            const QString sc =
                QKeySequence(config::shortcut(QStringLiteral("paste_plain")))
                    .toString(QKeySequence::NativeText);
            const QString label = sc.isEmpty()
                                      ? QStringLiteral("Paste as Plain Text")
                                      : QStringLiteral("Paste as Plain Text\t%1").arg(sc);
            auto *pastePlainAct = new QAction(label, menu);
            pastePlainAct->setObjectName(QStringLiteral("edit-paste-plain"));
            pastePlainAct->setIcon(utils::createControlIcon(
                QStringLiteral("clipboard-text"),
                QString::fromLatin1(theme::kMenuTextColor),
                theme::kMenuIconPx));
            bool canPaste = !te->isReadOnly();
            if (mo->indexOfMethod("canPastePlainText()") >= 0) {
                bool result = false;
                if (QMetaObject::invokeMethod(
                        widget, "canPastePlainText", Qt::DirectConnection, Q_RETURN_ARG(bool, result))) {
                    canPaste = result;
                }
            }
            pastePlainAct->setEnabled(canPaste);
            QObject::connect(pastePlainAct, &QAction::triggered, widget, [widget]() {
                QMetaObject::invokeMethod(widget, "pastePlainText", Qt::DirectConnection);
            });
            menu->addAction(pastePlainAct);
            insertedPastePlain = true;
        }
    }
    stdMenu->deleteLater();
    return menu;
}

void installLineEditContextMenu(QLineEdit *lineEdit) {
    if (!lineEdit || !lineEdit->property("_washi_menu_filter_installed").isNull()) {
        return;
    }
    lineEdit->setProperty("_washi_menu_filter_installed", true);
    lineEdit->installEventFilter(new LineEditContextMenuFilter(lineEdit));
}

// ---- ResizeCornerHint ----

void paintResizeCornerArc(
    QPainter &painter,
    const QRectF &rect,
    const QColor &color,
    double opacity,
    double inset,
    double arcRadius,
    double legLength,
    double strokeWidth) {
    const double alpha = std::max(0.0, std::min(1.0, opacity));
    if (alpha <= 0.0) {
        return;
    }
    const double rightX = rect.x() + rect.width() - inset;
    const double bottomY = rect.y() + rect.height() - inset;
    const double arcR = std::max(1.0, arcRadius);
    const double leg = std::max(0.0, legLength);

    QPainterPath path;
    path.moveTo(rightX, bottomY - arcR - leg);
    path.lineTo(rightX, bottomY - arcR);
    path.arcTo(QRectF(rightX - 2.0 * arcR, bottomY - 2.0 * arcR, 2.0 * arcR, 2.0 * arcR), 0.0, -90.0);
    path.lineTo(rightX - arcR - leg, bottomY);

    QColor penColor(color);
    penColor.setAlphaF(alpha);
    QPen pen(penColor, strokeWidth);
    pen.setCapStyle(Qt::RoundCap);
    pen.setJoinStyle(Qt::RoundJoin);

    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setPen(pen);
    painter.setBrush(Qt::NoBrush);
    painter.drawPath(path);
    painter.restore();
}

ResizeCornerHint::ResizeCornerHint(QWidget *parent) : QWidget(parent) {
    setObjectName(QStringLiteral("resizeCornerHint"));
    setAttribute(Qt::WA_TranslucentBackground, true);
    setAttribute(Qt::WA_TransparentForMouseEvents, true);
    setFocusPolicy(Qt::NoFocus);
    setFixedSize(kResizeCornerHintSize, kResizeCornerHintSize);
    hide();
}

void ResizeCornerHint::setColor(const QColor &color) {
    if (m_color == color) {
        return;
    }
    m_color = color;
    if (isVisible()) {
        update();
    }
}

void ResizeCornerHint::setFocused(bool focused) {
    if (m_focused == focused) {
        return;
    }
    m_focused = focused;
    syncVisibility();
}

void ResizeCornerHint::setHovered(bool hovered) {
    if (m_hovered == hovered) {
        return;
    }
    m_hovered = hovered;
    syncVisibility();
}

double ResizeCornerHint::effectiveOpacity() const {
    if (m_hovered) {
        return kResizeCornerHoverOpacity;
    }
    if (m_focused) {
        return kResizeCornerFocusedOpacity;
    }
    return 0.0;
}

void ResizeCornerHint::syncVisibility() {
    const bool shouldShow = effectiveOpacity() > 0.0;
    if (shouldShow) {
        if (isHidden()) {
            show();
        }
        raise();
        update();
    } else if (!isHidden()) {
        hide();
    }
}

void ResizeCornerHint::paintEvent(QPaintEvent *event) {
    Q_UNUSED(event);
    const double opacity = effectiveOpacity();
    if (opacity <= 0.0) {
        return;
    }
    QPainter p(this);
    paintResizeCornerArc(p, QRectF(rect()), m_color, opacity);
}

// ---- RoundedHairlineOverlay ----

RoundedHairlineOverlay::RoundedHairlineOverlay(
    QWidget *target,
    double radius,
    const QColor &color,
    QWidget *parent)
    : QWidget(parent ? parent : target),
      m_target(target),
      m_radius(radius),
      m_color(color) {
    setAttribute(Qt::WA_TransparentForMouseEvents, true);
    setAttribute(Qt::WA_TranslucentBackground, true);
    setAttribute(Qt::WA_NoSystemBackground, true);
    setFocusPolicy(Qt::NoFocus);
    if (m_target) {
        m_target->installEventFilter(this);
        syncToTarget();
    }
}

void RoundedHairlineOverlay::setColor(const QColor &color) {
    if (m_color == color) {
        return;
    }
    m_color = color;
    update();
}

void RoundedHairlineOverlay::syncToTarget() {
    if (!m_target) {
        return;
    }
    const QRect geo =
        (parentWidget() == m_target.data()) ? m_target->rect() : m_target->geometry();
    if (geometry() != geo) {
        setGeometry(geo);
    }
    raise();
}

bool RoundedHairlineOverlay::eventFilter(QObject *obj, QEvent *event) {
    if (obj == m_target.data() &&
        (event->type() == QEvent::Resize || event->type() == QEvent::Move ||
         event->type() == QEvent::Show)) {
        syncToTarget();
    }
    return QWidget::eventFilter(obj, event);
}

void RoundedHairlineOverlay::paintEvent(QPaintEvent *event) {
    Q_UNUSED(event);
    if (!m_color.isValid() || m_color.alpha() == 0 || width() <= 1 || height() <= 1) {
        return;
    }
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(m_color, theme::kWindowHairlineWidthPx));
    const double half = theme::kWindowHairlineWidthPx * 0.5;
    const double r = std::max(0.0, m_radius - half);
    painter.drawRoundedRect(
        QRectF(rect()).adjusted(half, half, -half, -half), r, r);
}

}  // namespace washi::widgets
