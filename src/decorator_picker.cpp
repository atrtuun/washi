#include "decorator_picker.h"

#include "decorator_manager.h"
#include "file_picker.h"
#include "focus_ring.h"
#include "note_decorator.h"
#include "note_widgets.h"
#include "note_window.h"
#include "qt_compat.h"
#include "storage.h"
#include "theme.h"
#include "utils.h"
#include "widgets.h"

#include <QApplication>
#include <QButtonGroup>
#include <QCloseEvent>
#include <QColor>
#include <QCursor>
#include <QDir>
#include <QDynamicPropertyChangeEvent>
#include <QEnterEvent>
#include <QFile>
#include <QFileInfo>
#include <QFocusEvent>
#include <QFont>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHideEvent>
#include <QImage>
#include <QKeyEvent>
#include <QMessageBox>
#include <QMetaObject>
#include <QMouseEvent>
#include <QMoveEvent>
#include <QPainter>
#include <QPalette>
#include <QPen>
#include <QPixmap>
#include <QPointer>
#include <QRectF>
#include <QScrollBar>
#include <QShowEvent>
#include <QSvgRenderer>
#include <QTimer>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <QWindow>

#include <algorithm>
#include <array>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

namespace washi {

namespace {

constexpr const char *kControlBg = "#383838";
constexpr const char *kControlBgHover = "#444444";
constexpr const char *kControlBgPressed = "#303030";
constexpr const char *kControlBorder = "#4a4a4a";
constexpr const char *kControlBorderHover = "#666666";
constexpr const char *kControlText = "#f2f2f2";
constexpr const char *kControlDisabledBg = "#2f2f2f";
constexpr const char *kControlDisabledBorder = "#3c3c3c";
constexpr const char *kControlDisabledText = "#757575";
constexpr const char *kControlSelectedDisabledBg = "#4a4a4a";
constexpr const char *kControlSelectedDisabledBorder = "#555555";
constexpr const char *kControlSelectedDisabledText = "#a4a4a4";

constexpr const char *kThumbDefaultBg = "#f0f0f0";
constexpr const char *kThumbBorder = "#3c3c3c";
constexpr const char *kThumbBorderHover = "#777777";
constexpr const char *kThumbFallbackTextLightBg = "#555555";
constexpr const char *kThumbFallbackTextDarkBg = "#a8a8a8";

double normalizedThumbDpr(const QWidget *w) {
    const double raw = w ? static_cast<double>(w->devicePixelRatioF()) : 1.0;
    return std::round(std::clamp(raw, 1.0, 4.0) * 1000.0) / 1000.0;
}

int thumbPhysPx(double dpr) {
    return std::max(1, static_cast<int>(std::lround(56.0 * dpr)));
}

QColor resolvePreviewBgColor(const QString &colorSpec) {
    const QColor parsed(colorSpec);
    return parsed.isValid() ? parsed : QColor(QLatin1String(kThumbDefaultBg));
}

QColor blendTowardWhite(const QColor &base, double factor) {
    const double t = std::clamp(factor, 0.0, 1.0);
    const int r = static_cast<int>(std::lround(base.red() + (255 - base.red()) * t));
    const int g = static_cast<int>(std::lround(base.green() + (255 - base.green()) * t));
    const int b = static_cast<int>(std::lround(base.blue() + (255 - base.blue()) * t));
    return QColor(r, g, b);
}

constexpr const char *kDangerBg = "#3a2424";
constexpr const char *kDangerBgHover = "#432626";
constexpr const char *kDangerBgPressed = "#2d1a1a";
constexpr const char *kDangerBorder = "#5a3030";
constexpr const char *kDangerBorderHover = "#943e3e";
constexpr const char *kDangerBorderPressed = "#ef5350";
constexpr const char *kDangerText = "#e57373";
constexpr const char *kDangerDisabledBg = "#2f2f2f";
constexpr const char *kDangerDisabledBorder = "#3c3c3c";
constexpr const char *kDangerDisabledText = "#757575";
// SvgIconEngine renders QIcon::Disabled at 0.40 opacity; #d8d8d8 over #2f2f2f composites to ~#727272.
constexpr const char *kDangerDisabledIconBase = "#d8d8d8";

constexpr int kRowIconPx = 12;
constexpr int kRowIconGap = 6;
constexpr const char *kRowIconColor = "#cccccc";
constexpr const char *kRowIconActive = "#ffffff";

constexpr int kOutsideDismissSettleMs = 40;
constexpr int kSystemMoveSettleMs = 250;
constexpr int kNullFocusGraceMs = 250;

struct AnchorPreset {
    const char *id;
    const char *symbol;
    const char *tip;
};

constexpr std::array<AnchorPreset, 9> kAnchorPresets = {{
    {"top_left", "\xE2\x86\x96", "Top-Left"},
    {"top_center", "\xE2\x86\x91", "Top-Center"},
    {"top_right", "\xE2\x86\x97", "Top-Right"},
    {"middle_left", "\xE2\x86\x90", "Middle-Left"},
    {"center", "\xE2\x80\xA2", "Center (Watermark)"},
    {"middle_right", "\xE2\x86\x92", "Middle-Right"},
    {"bottom_left", "\xE2\x86\x99", "Bottom-Left"},
    {"bottom_center", "\xE2\x86\x93", "Bottom-Center"},
    {"bottom_right", "\xE2\x86\x98", "Bottom-Right"},
}};

QLabel *makePaletteLabel(
    QWidget *parent,
    const QString &objectName,
    const QString &text,
    const QColor &color,
    double pointSize,
    QFont::Weight weight = QFont::Normal) {
    auto *lbl = new QLabel(text, parent);
    lbl->setObjectName(objectName);
    QFont font(lbl->font());
    font.setPointSizeF(pointSize);
    font.setWeight(weight);
    lbl->setFont(font);
    QPalette pal = lbl->palette();
    const QColor disabledColor{QLatin1String(kControlDisabledText)};
    pal.setColor(QPalette::Active, QPalette::WindowText, color);
    pal.setColor(QPalette::Inactive, QPalette::WindowText, color);
    pal.setColor(QPalette::Disabled, QPalette::WindowText, disabledColor);
    pal.setColor(QPalette::Active, QPalette::Text, color);
    pal.setColor(QPalette::Inactive, QPalette::Text, color);
    pal.setColor(QPalette::Disabled, QPalette::Text, disabledColor);
    lbl->setPalette(pal);
    return lbl;
}

std::pair<QHBoxLayout *, QLabel *> makeControlHeader(
    QWidget *frame, const QString &iconName, const QString &title) {
    auto *row = new QHBoxLayout();
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(kRowIconGap);

    auto *mark = new widgets::DprPixmapLabel(
        [iconName](double dpr) {
            return utils::iconPixmap(
                iconName, QLatin1String(kRowIconColor), kRowIconPx, 0.0, dpr);
        },
        frame);
    mark->setObjectName(QStringLiteral("controlIcon_") + iconName);
    mark->setFixedSize(kRowIconPx, kRowIconPx);
    mark->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    row->addWidget(mark, 0, Qt::AlignVCenter);

    auto *titleLbl = makePaletteLabel(
        frame,
        QStringLiteral("controlTitle_") + iconName,
        title,
        QColor(QStringLiteral("#ffffff")),
        8.5,
        QFont::DemiBold);
    row->addWidget(titleLbl, 0, Qt::AlignVCenter);
    row->addStretch(1);

    auto *valueLbl = makePaletteLabel(
        frame,
        QStringLiteral("controlValue_") + iconName,
        {},
        QColor(QLatin1String(theme::kFocusRingColor)),
        8.5,
        QFont::Medium);
    valueLbl->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    row->addWidget(valueLbl, 0, Qt::AlignVCenter);
    return {row, valueLbl};
}

QString controlButtonQss(
    const QString &selector,
    int radius,
    const QString &padding = QStringLiteral("0px"),
    std::optional<double> fontSizePt = std::nullopt,
    bool selected = false,
    const QString &textColor = QLatin1String(kControlText)) {
    const QString idleBg = selected ? QLatin1String(theme::kFocusRingColor) : QLatin1String(kControlBg);
    const QString idleBorder =
        selected ? QLatin1String(theme::kFocusRingColor) : QLatin1String(kControlBorder);
    const QString idleText = selected ? QStringLiteral("#ffffff") : textColor;
    const QString hoverBg =
        selected ? QLatin1String(theme::kFocusRingHoverColor) : QLatin1String(kControlBgHover);
    const QString hoverBorder =
        selected ? QLatin1String(theme::kFocusRingHoverColor) : QLatin1String(kControlBorderHover);
    const QString pressedBg =
        selected ? QStringLiteral("#43a047") : QLatin1String(kControlBgPressed);
    const QString pressedBorder =
        selected ? QStringLiteral("#43a047") : QLatin1String(kControlBorder);
    const QString focusBgRule =
        selected ? QStringLiteral("background-color: %1;").arg(QLatin1String(theme::kFocusRingHoverColor))
                 : QString();
    const QString focusBorder =
        selected ? QLatin1String(theme::kFocusRingHoverColor) : QLatin1String(theme::kFocusRingColor);
    const QString fontSizeRule =
        fontSizePt.has_value() ? QStringLiteral("font-size: %1pt;").arg(*fontSizePt, 0, 'f', 1)
                               : QString();
    const QString disabledBg =
        selected ? QLatin1String(kControlSelectedDisabledBg) : QLatin1String(kControlDisabledBg);
    const QString disabledBorder =
        selected ? QLatin1String(kControlSelectedDisabledBorder)
                 : QLatin1String(kControlDisabledBorder);
    const QString disabledText =
        selected ? QLatin1String(kControlSelectedDisabledText)
                 : QLatin1String(kControlDisabledText);

    return QStringLiteral(
               "%1 {"
               "  background-color: %2;"
               "  color: %3;"
               "  border: 1px solid %4;"
               "  border-radius: %5px;"
               "  padding: %6;"
               "  %7"
               "  font-weight: 500;"
               "  outline: none;"
               "}"
               "%1:hover {"
               "  background-color: %8;"
               "  border-color: %9;"
               "  color: #ffffff;"
               "}"
               "%1:pressed {"
               "  background-color: %10;"
               "  border-color: %11;"
               "  color: #ffffff;"
               "}"
               "%1[%12=\"true\"]:focus {"
               "  %13"
               "  border-color: %14;"
               "}"
               "%1[%12=\"true\"]:focus:hover {"
               "  border-color: %15;"
               "}")
               .arg(selector, idleBg, idleText, idleBorder)
               .arg(radius)
               .arg(padding, fontSizeRule, hoverBg, hoverBorder, pressedBg, pressedBorder,
                    QLatin1String(focus_ring::kKeyboardFocusProperty), focusBgRule, focusBorder,
                    QLatin1String(theme::kFocusRingHoverColor)) +
           QStringLiteral(
               "%1:disabled {"
               "  background-color: %2;"
               "  border-color: %3;"
               "  color: %4;"
               "}")
               .arg(selector, disabledBg, disabledBorder, disabledText);
}

class AnchorCellButton : public QPushButton {
public:
    AnchorCellButton(
        const QString &text,
        int row,
        int col,
        std::function<void(int)> onNavigate,
        QWidget *parent = nullptr)
        : QPushButton(text, parent),
          m_row(row),
          m_col(col),
          m_onNavigate(std::move(onNavigate)) {}

protected:
    void keyPressEvent(QKeyEvent *event) override {
        const int key = event->key();
        if (key == Qt::Key_Left) {
            const int dCol = (layoutDirection() == Qt::RightToLeft) ? 1 : -1;
            const int nextCol = std::clamp(m_col + dCol, 0, 2);
            if (nextCol != m_col && m_onNavigate) {
                m_onNavigate(m_row * 3 + nextCol);
            }
            event->accept();
            return;
        }
        if (key == Qt::Key_Right) {
            const int dCol = (layoutDirection() == Qt::RightToLeft) ? -1 : 1;
            const int nextCol = std::clamp(m_col + dCol, 0, 2);
            if (nextCol != m_col && m_onNavigate) {
                m_onNavigate(m_row * 3 + nextCol);
            }
            event->accept();
            return;
        }
        if (key == Qt::Key_Up) {
            const int nextRow = std::clamp(m_row - 1, 0, 2);
            if (nextRow != m_row && m_onNavigate) {
                m_onNavigate(nextRow * 3 + m_col);
            }
            event->accept();
            return;
        }
        if (key == Qt::Key_Down) {
            const int nextRow = std::clamp(m_row + 1, 0, 2);
            if (nextRow != m_row && m_onNavigate) {
                m_onNavigate(nextRow * 3 + m_col);
            }
            event->accept();
            return;
        }
        if (key == Qt::Key_Home) {
            if (m_onNavigate) {
                m_onNavigate(0);
            }
            event->accept();
            return;
        }
        if (key == Qt::Key_End) {
            if (m_onNavigate) {
                m_onNavigate(static_cast<int>(kAnchorPresets.size()) - 1);
            }
            event->accept();
            return;
        }
        if (key == Qt::Key_Return || key == Qt::Key_Enter) {
            click();
            event->accept();
            return;
        }
        QPushButton::keyPressEvent(event);
    }

private:
    int m_row = 0;
    int m_col = 0;
    std::function<void(int)> m_onNavigate;
};

}  // namespace

// ---- DecoratorThumbnailCard ----

DecoratorThumbnailCard::DecoratorThumbnailCard(
    const QString &decoratorId,
    const QString &imagePath,
    bool isSelected,
    bool isCustom,
    const QString &previewBgColor,
    QWidget *parent,
    bool deferThumbnail)
    : QFrame(parent),
      m_decoratorId(decoratorId),
      m_imagePath(imagePath),
      m_isSelected(isSelected),
      m_isCustom(isCustom),
      m_previewBgColor(resolvePreviewBgColor(previewBgColor)),
      m_deferThumbnail(deferThumbnail) {
    setObjectName(QStringLiteral("decoratorThumbnailCard"));
    setFixedSize(72, 72);
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_Hover, true);
    setupUi();
    applyStyle();
}

void DecoratorThumbnailCard::setupUi() {
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(6, 6, 6, 6);
    layout->setSpacing(0);

    const QString fallbackColor =
        utils::isDarkColor(m_previewBgColor.name())
            ? QLatin1String(kThumbFallbackTextDarkBg)
            : QLatin1String(kThumbFallbackTextLightBg);
    m_imgLabel = new QLabel(this);
    m_imgLabel->setObjectName(QStringLiteral("decoratorThumbImage"));
    m_imgLabel->setStyleSheet(
        QStringLiteral(
            "QLabel#decoratorThumbImage {"
            "  background: transparent; border: none; color: %1; font-size: 10px;"
            "}")
            .arg(fallbackColor));
    m_imgLabel->setAlignment(Qt::AlignCenter);

    if (!m_deferThumbnail) {
        refreshThumbnailPixmap(true);
    } else if (m_imagePath.isEmpty() || !QFile::exists(m_imagePath)) {
        m_imgLabel->setText(QStringLiteral("?"));
        m_lastThumbDpr = normalizedThumbDpr(this);
        m_hasThumbPixmap = true;
    }
    layout->addWidget(m_imgLabel);

    if (m_isCustom) {
        m_delBtn = new QPushButton(this);
        m_delBtn->setObjectName(QStringLiteral("decoratorThumbDelete"));
        m_delBtn->setFixedSize(16, 16);
        m_delBtn->setIcon(utils::createCloseIcon(QStringLiteral("#ffffff"), 10));
        m_delBtn->setIconSize(QSize(10, 10));
        m_delBtn->setCursor(Qt::PointingHandCursor);
        m_delBtn->setToolTip(QStringLiteral("Delete from decorator library"));
        m_delBtn->setStyleSheet(
            QStringLiteral(
                "QPushButton#decoratorThumbDelete {"
                "  background-color: rgba(220, 50, 50, 0.85);"
                "  border: 1px solid transparent;"
                "  border-radius: 8px;"
                "  padding: 0px;"
                "  outline: none;"
                "}"
                "QPushButton#decoratorThumbDelete:hover {"
                "  background-color: rgba(255, 30, 30, 1.0);"
                "}"
                "QPushButton#decoratorThumbDelete:pressed {"
                "  background-color: #c42b1c;"
                "}"
                "QPushButton#decoratorThumbDelete[%1=\"true\"]:focus {"
                "  border-color: %2;"
                "}"
                "QPushButton#decoratorThumbDelete[%1=\"true\"]:focus:hover {"
                "  border-color: %3;"
                "}")
                .arg(
                    QLatin1String(focus_ring::kKeyboardFocusProperty),
                    QLatin1String(theme::kFocusRingColor),
                    QLatin1String(theme::kFocusRingHoverColor)));
        m_delBtn->move(width() - 18, 2);
        m_delBtn->hide();
        m_delBtn->installEventFilter(this);
        connect(m_delBtn, &QPushButton::clicked, this, [this]() {
            emit deleteRequested(m_decoratorId);
        });
    }
}

bool DecoratorThumbnailCard::hasThumbnailForDpr(double dpr) const noexcept {
    return m_hasThumbPixmap && std::abs(dpr - m_lastThumbDpr) <= 0.001;
}

void DecoratorThumbnailCard::ensureThumbnailLoaded() {
    refreshThumbnailPixmap(false);
}

void DecoratorThumbnailCard::applyThumbnailImage(const QImage &image, double dpr) {
    if (!m_imgLabel) {
        return;
    }
    if (image.isNull()) {
        m_imgLabel->setText(QStringLiteral("?"));
        m_lastThumbDpr = dpr;
        m_hasThumbPixmap = true;
        return;
    }
    QPixmap pix = QPixmap::fromImage(image);
    pix.setDevicePixelRatio(dpr);
    m_imgLabel->setPixmap(pix);
    m_lastThumbDpr = dpr;
    m_hasThumbPixmap = true;
}

void DecoratorThumbnailCard::refreshThumbnailPixmap(bool force) {
    if (!m_imgLabel) {
        return;
    }
    const double dpr = normalizedThumbDpr(this);
    if (m_imagePath.isEmpty() || !QFile::exists(m_imagePath)) {
        m_imgLabel->setText(QStringLiteral("?"));
        m_lastThumbDpr = dpr;
        m_hasThumbPixmap = true;
        return;
    }
    if (!force && hasThumbnailForDpr(dpr)) {
        return;
    }

    const int physPx = thumbPhysPx(dpr);
    if (m_imagePath.endsWith(QLatin1String(".svg"), Qt::CaseInsensitive)) {
        QSvgRenderer renderer(m_imagePath);
        if (renderer.isValid()) {
            QSizeF srcSize = renderer.viewBoxF().size();
            if (srcSize.isEmpty()) {
                srcSize = QSizeF(renderer.defaultSize());
            }
            QSize targetPhys(physPx, physPx);
            if (srcSize.width() > 0.0 && srcSize.height() > 0.0) {
                const double scale =
                    std::min(physPx / srcSize.width(), physPx / srcSize.height());
                targetPhys = QSize(
                    std::max(1, static_cast<int>(std::lround(srcSize.width() * scale))),
                    std::max(1, static_cast<int>(std::lround(srcSize.height() * scale))));
            }
            QPixmap pix(targetPhys);
            pix.fill(Qt::transparent);
            {
                QPainter p(&pix);
                p.setRenderHint(QPainter::Antialiasing, true);
                p.setRenderHint(QPainter::SmoothPixmapTransform, true);
                renderer.render(
                    &p, QRectF(0.0, 0.0, targetPhys.width(), targetPhys.height()));
            }
            pix.setDevicePixelRatio(dpr);
            m_imgLabel->setPixmap(pix);
            m_lastThumbDpr = dpr;
            m_hasThumbPixmap = true;
            return;
        }
    }

    const QImage cachedHint = NoteDecorator::cachedSourceImage(m_imagePath);
    const QImage thumb =
        decorators::loadDecoratorThumbnailImage(m_imagePath, physPx, cachedHint);
    applyThumbnailImage(thumb, dpr);
}

bool DecoratorThumbnailCard::event(QEvent *event) {
    if (compat::isDevicePixelRatioChangeEvent(event) &&
        (!m_deferThumbnail || m_hasThumbPixmap)) {
        refreshThumbnailPixmap(true);
    } else if (event && event->type() == QEvent::DynamicPropertyChange) {
        const auto *propEvent =
            static_cast<const QDynamicPropertyChangeEvent *>(event);
        if (propEvent->propertyName() == focus_ring::kKeyboardFocusProperty) {
            syncDeleteButtonVisibility();
        }
    }
    return QFrame::event(event);
}

bool DecoratorThumbnailCard::eventFilter(QObject *watched, QEvent *event) {
    if (watched == m_delBtn && event) {
        switch (event->type()) {
        case QEvent::Enter:
        case QEvent::Leave:
        case QEvent::FocusIn:
        case QEvent::FocusOut:
            syncDeleteButtonVisibility();
            break;
        case QEvent::DynamicPropertyChange: {
            const auto *propEvent =
                static_cast<const QDynamicPropertyChangeEvent *>(event);
            if (propEvent->propertyName() == focus_ring::kKeyboardFocusProperty) {
                syncDeleteButtonVisibility();
            }
            break;
        }
        default:
            break;
        }
    }
    return QFrame::eventFilter(watched, event);
}

void DecoratorThumbnailCard::showEvent(QShowEvent *event) {
    QFrame::showEvent(event);
    if (!m_deferThumbnail || m_hasThumbPixmap) {
        refreshThumbnailPixmap(false);
    }
}

void DecoratorThumbnailCard::setSelected(bool selected) {
    if (m_isSelected == selected) {
        return;
    }
    m_isSelected = selected;
    applyStyle();
}

void DecoratorThumbnailCard::setPreviewBgColor(const QColor &color) {
    const QColor resolved = color.isValid() ? color : QColor(QLatin1String(kThumbDefaultBg));
    if (m_previewBgColor == resolved) {
        return;
    }
    m_previewBgColor = resolved;
    if (m_imgLabel) {
        const QString fallbackColor =
            utils::isDarkColor(m_previewBgColor.name())
                ? QLatin1String(kThumbFallbackTextDarkBg)
                : QLatin1String(kThumbFallbackTextLightBg);
        m_imgLabel->setStyleSheet(
            QStringLiteral(
                "QLabel#decoratorThumbImage {"
                "  background: transparent; border: none; color: %1; font-size: 10px;"
                "}")
                .arg(fallbackColor));
    }
    applyStyle();
}

void DecoratorThumbnailCard::applyStyle() {
    const QString baseHex = m_previewBgColor.name();
    const bool isDark = utils::isDarkColor(baseHex);
    const QString hoverHex = blendTowardWhite(m_previewBgColor, isDark ? 0.08 : 0.20).name();
    const QString idleBg = baseHex;
    const QString idleBorder =
        m_isSelected ? QLatin1String(theme::kFocusRingColor) : QLatin1String(kThumbBorder);
    const QString hoverBg = hoverHex;
    const QString hoverBorder =
        m_isSelected ? QLatin1String(theme::kFocusRingHoverColor) : QLatin1String(kThumbBorderHover);
    const QString focusBgRule =
        m_isSelected ? QStringLiteral("background-color: %1;").arg(hoverHex) : QString();
    const QString focusBorder =
        m_isSelected ? QLatin1String(theme::kFocusRingHoverColor)
                     : QLatin1String(theme::kFocusRingColor);

    setStyleSheet(
        QStringLiteral(
            "QFrame#decoratorThumbnailCard {"
            "  background-color: %1;"
            "  border: 2px solid %2;"
            "  border-radius: 8px;"
            "}"
            "QFrame#decoratorThumbnailCard:hover {"
            "  background-color: %3;"
            "  border-color: %4;"
            "}"
            "QFrame#decoratorThumbnailCard[%5=\"true\"]:focus {"
            "  %6"
            "  border-color: %7;"
            "}"
            "QFrame#decoratorThumbnailCard[%5=\"true\"]:focus:hover {"
            "  border-color: %8;"
            "}")
            .arg(idleBg, idleBorder, hoverBg, hoverBorder,
                 QLatin1String(focus_ring::kKeyboardFocusProperty),
                 focusBgRule, focusBorder, QLatin1String(theme::kFocusRingHoverColor)));
}

void DecoratorThumbnailCard::syncDeleteButtonVisibility() {
    if (!m_delBtn) {
        return;
    }
    const bool hovered = underMouse() || m_delBtn->underMouse();
    const bool keyboardFocused =
        focus_ring::isFocusVisible(this) || focus_ring::isFocusVisible(m_delBtn);
    m_delBtn->setVisible(hovered || keyboardFocused);
}

void DecoratorThumbnailCard::enterEvent(QEnterEvent *event) {
    QFrame::enterEvent(event);
    syncDeleteButtonVisibility();
}

void DecoratorThumbnailCard::leaveEvent(QEvent *event) {
    QFrame::leaveEvent(event);
    syncDeleteButtonVisibility();
}

void DecoratorThumbnailCard::focusInEvent(QFocusEvent *event) {
    QFrame::focusInEvent(event);
    syncDeleteButtonVisibility();
}

void DecoratorThumbnailCard::focusOutEvent(QFocusEvent *event) {
    QFrame::focusOutEvent(event);
    syncDeleteButtonVisibility();
}

void DecoratorThumbnailCard::resizeEvent(QResizeEvent *event) {
    QFrame::resizeEvent(event);
    if (m_delBtn) {
        m_delBtn->move(width() - 18, 2);
        m_delBtn->raise();
    }
}

void DecoratorThumbnailCard::mousePressEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton) {
        setFocus(Qt::MouseFocusReason);
        emit clicked(m_decoratorId);
    }
    QFrame::mousePressEvent(event);
}

void DecoratorThumbnailCard::keyPressEvent(QKeyEvent *event) {
    const int k = event->key();
    if (k == Qt::Key_Return || k == Qt::Key_Enter || k == Qt::Key_Space) {
        emit clicked(m_decoratorId);
        event->accept();
        return;
    }
    if (k == Qt::Key_Left) {
        emit navigateRequested(-1);
        event->accept();
        return;
    }
    if (k == Qt::Key_Right) {
        emit navigateRequested(1);
        event->accept();
        return;
    }
    QFrame::keyPressEvent(event);
}

// ---- HorizontalPreviewScrollArea ----

HorizontalPreviewScrollArea::HorizontalPreviewScrollArea(QWidget *parent)
    : QScrollArea(parent) {}

void HorizontalPreviewScrollArea::wheelEvent(QWheelEvent *event) {
    const int delta =
        event->angleDelta().y() != 0 ? event->angleDelta().y() : event->angleDelta().x();
    if (delta != 0) {
        QScrollBar *hBar = horizontalScrollBar();
        if (hBar && hBar->maximum() > 0) {
            hBar->setValue(hBar->value() - delta);
            event->accept();
            return;
        }
    }
    QScrollArea::wheelEvent(event);
}

struct DecoratorPickerDialog::ModalChildGuard {
    explicit ModalChildGuard(DecoratorPickerDialog *dlg) : dialog(dlg) {
        if (!dialog) {
            return;
        }
        ++dialog->m_modalChildDepth;
        dialog->m_pendingOutsidePress = false;
        if (dialog->m_outsideDismissTimer) {
            dialog->m_outsideDismissTimer->stop();
        }
    }

    ~ModalChildGuard() {
        if (!dialog) {
            return;
        }
        if (dialog->m_modalChildDepth > 0) {
            --dialog->m_modalChildDepth;
        }
        if (dialog->m_modalChildDepth == 0) {
            dialog->m_pendingOutsidePress = false;
            if (dialog->m_outsideDismissTimer) {
                dialog->m_outsideDismissTimer->stop();
            }
            dialog->m_suppressNullFocusUntil =
                std::chrono::steady_clock::now() +
                std::chrono::milliseconds(kNullFocusGraceMs);
            if (dialog->isVisible() && !dialog->m_isClosing) {
                dialog->raise();
                dialog->activateWindow();
            }
        }
    }

    ModalChildGuard(const ModalChildGuard &) = delete;
    ModalChildGuard &operator=(const ModalChildGuard &) = delete;

    QPointer<DecoratorPickerDialog> dialog;
};

// ---- DecoratorPickerDialog ----

struct DecoratorPickerDialog::ThumbnailWorker {
    struct Job {
        std::uint64_t gen = 0;
        QPointer<DecoratorThumbnailCard> card;
        const void *cardKey = nullptr;
        QString sourcePath;
        QString thumbCachePath;
        QString scaledCachePath;
        QImage cachedSourceHint;
        int physPx = 56;
        double dpr = 1.0;
    };

    explicit ThumbnailWorker(DecoratorPickerDialog *dialog)
        : owner(dialog) {}

    void enqueue(Job job, bool front) {
        std::lock_guard<std::mutex> lock(mutex);
        if (stopping || job.gen != activeGen) {
            return;
        }
        if (inFlightCardKey == job.cardKey && inFlightPhysPx == job.physPx &&
            inFlightGen == job.gen) {
            return;
        }
        for (auto it = queue.begin(); it != queue.end(); ++it) {
            if (it->cardKey == job.cardKey && it->physPx == job.physPx) {
                if (!front) {
                    return;
                }
                queue.erase(it);
                break;
            }
        }
        if (front) {
            queue.push_front(std::move(job));
        } else {
            queue.push_back(std::move(job));
        }
        if (!thread.joinable()) {
            thread = std::thread([this]() { run(); });
        }
        cv.notify_one();
    }

    void reset(std::uint64_t newGen) {
        std::lock_guard<std::mutex> lock(mutex);
        activeGen = newGen;
        queue.clear();
    }

    void shutdown() {
        {
            std::lock_guard<std::mutex> lock(mutex);
            stopping = true;
            ++activeGen;
            queue.clear();
        }
        cv.notify_all();
        if (thread.joinable()) {
            thread.join();
        }
    }

    void run() {
        for (;;) {
            Job job;
            {
                std::unique_lock<std::mutex> lock(mutex);
                cv.wait(lock, [this]() { return stopping || !queue.empty(); });
                if (stopping) {
                    return;
                }
                job = std::move(queue.front());
                queue.pop_front();
                if (job.gen != activeGen) {
                    continue;
                }
                inFlightCardKey = job.cardKey;
                inFlightPhysPx = job.physPx;
                inFlightGen = job.gen;
            }

            QImage thumb = decorators::loadDecoratorThumbnailImageWithPaths(
                job.sourcePath,
                job.thumbCachePath,
                job.scaledCachePath,
                job.physPx,
                job.cachedSourceHint);

            bool shouldDispatch = false;
            bool queueDrained = false;
            {
                std::lock_guard<std::mutex> lock(mutex);
                inFlightCardKey = nullptr;
                inFlightPhysPx = 0;
                inFlightGen = 0;
                shouldDispatch = (!stopping && job.gen == activeGen);
                queueDrained = (!stopping && queue.empty());
            }

            if (shouldDispatch && owner) {
                const QPointer<DecoratorPickerDialog> safeOwner(owner);
                const QPointer<DecoratorThumbnailCard> card = job.card;
                const std::uint64_t gen = job.gen;
                const double dpr = job.dpr;
                QMetaObject::invokeMethod(
                    owner,
                    [safeOwner, card, gen, dpr, thumb = std::move(thumb)]() {
                        if (!safeOwner || gen != safeOwner->m_thumbLoadGen || !card) {
                            return;
                        }
                        card->applyThumbnailImage(thumb, dpr);
                    },
                    Qt::QueuedConnection);
            }

            if (queueDrained) {
                decorators::releaseTemporaryImageHeap();
            }
        }
    }

    DecoratorPickerDialog *owner = nullptr;
    std::mutex mutex;
    std::condition_variable cv;
    std::deque<Job> queue;
    std::uint64_t activeGen = 0;
    const void *inFlightCardKey = nullptr;
    int inFlightPhysPx = 0;
    std::uint64_t inFlightGen = 0;
    bool stopping = false;
    std::thread thread;
};

DecoratorPickerDialog::DecoratorPickerDialog(
    const QString &currentDecoratorId,
    double currentSize,
    double currentOpacity,
    const QString &currentAnchor,
    bool currentFlipH,
    bool currentFlipV,
    const QString &previewBgColor,
    QWidget *parent)
    : QWidget(parent, Qt::Tool | Qt::FramelessWindowHint),
      m_currentDecoratorId(decorators::normalizeDecoratorId(currentDecoratorId)),
      m_currentSize(std::clamp(currentSize, config::kMinDecoratorSize, config::kMaxDecoratorSize)),
      m_currentOpacity(
          std::clamp(currentOpacity, config::kMinDecoratorOpacity, config::kMaxDecoratorOpacity)),
      m_currentAnchor(
          config::validDecoratorAnchors().contains(currentAnchor)
              ? currentAnchor
              : QString::fromLatin1(config::kDefaultDecoratorAnchor)),
      m_currentFlipH(currentFlipH),
      m_currentFlipV(currentFlipV),
      m_previewBgColor(resolvePreviewBgColor(previewBgColor)),
      m_thumbWorker(std::make_unique<ThumbnailWorker>(this)) {
    setObjectName(QStringLiteral("decoratorPickerDialog"));
    setWindowTitle(QStringLiteral("Customize Decoration"));
    setAttribute(Qt::WA_StyledBackground, true);
    setAttribute(Qt::WA_TranslucentBackground, true);
    if (m_currentDecoratorId != QLatin1String("none") &&
        decorators::getDecoratorImagePath(m_currentDecoratorId).isEmpty()) {
        m_currentDecoratorId = QStringLiteral("none");
        m_currentFlipH = false;
        m_currentFlipV = false;
    }
    theme::pinPalette(this);
    m_outsideDismissTimer = new QTimer(this);
    m_outsideDismissTimer->setSingleShot(true);
    m_outsideDismissTimer->setInterval(kOutsideDismissSettleMs);
    connect(
        m_outsideDismissTimer,
        &QTimer::timeout,
        this,
        &DecoratorPickerDialog::checkOutsideDismiss);

    m_systemMoveTimer = new QTimer(this);
    m_systemMoveTimer->setSingleShot(true);
    m_systemMoveTimer->setInterval(kSystemMoveSettleMs);
    connect(
        m_systemMoveTimer,
        &QTimer::timeout,
        this,
        &DecoratorPickerDialog::onSystemMoveSettled);
    setupUi();
}

DecoratorPickerDialog::~DecoratorPickerDialog() {
    removeOutsideDismissTracking();
    disconnect(m_ownerThemeConn);
    if (m_thumbWorker) {
        m_thumbWorker->shutdown();
    }
}

StickyNote *DecoratorPickerDialog::ownerNote() const noexcept {
    return m_ownerNote.data();
}

void DecoratorPickerDialog::setOwnerNote(washi::StickyNote *note) {
    if (m_ownerNote.data() == note) {
        return;
    }
    disconnect(m_ownerThemeConn);
    m_ownerThemeConn = {};
    m_ownerNote = note;
    if (note) {
        m_ownerThemeConn = connect(
            note,
            &StickyNote::themeChanged,
            this,
            [this](const QString &themeName) {
                setPreviewBgColor(utils::getTheme(themeName).bg);
            });
    }
}

void DecoratorPickerDialog::setPreviewBgColor(const QString &colorSpec) {
    const QColor resolved = resolvePreviewBgColor(colorSpec);
    if (m_previewBgColor == resolved) {
        return;
    }
    m_previewBgColor = resolved;
    for (DecoratorThumbnailCard *card : m_cards) {
        if (card) {
            card->setPreviewBgColor(m_previewBgColor);
        }
    }
}

void DecoratorPickerDialog::setupUi() {
    setFixedWidth(330);
    auto *mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(14, 14, 14, 14);
    mainLayout->setSpacing(10);

    // 1. Header bar (drag handle + title + close)
    auto *headerWidget = new QWidget(this);
    headerWidget->setObjectName(QStringLiteral("dialogHeader"));
    headerWidget->setCursor(QCursor(Qt::SizeAllCursor));
    headerWidget->setToolTip(QStringLiteral("Click and drag to move panel"));
    auto *headerLayout = new QHBoxLayout(headerWidget);
    headerLayout->setContentsMargins(0, 0, 0, 0);
    headerLayout->setSpacing(6);

    auto *titleLbl = makePaletteLabel(
        headerWidget,
        QStringLiteral("decoratorPickerTitle"),
        QStringLiteral("Customize Decoration"),
        QColor(QStringLiteral("#ffffff")),
        10.5,
        QFont::DemiBold);
    titleLbl->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    headerLayout->addWidget(titleLbl);
    headerLayout->addStretch();

    m_closeBtn = new QPushButton(headerWidget);
    m_closeBtn->setObjectName(QStringLiteral("decoratorPickerClose"));
    m_closeBtn->setFixedSize(22, 22);
    m_closeBtn->setIcon(utils::createCloseIcon(QStringLiteral("#aaaaaa"), 12));
    m_closeBtn->setIconSize(QSize(12, 12));
    m_closeBtn->setCursor(Qt::PointingHandCursor);
    m_closeBtn->setToolTip(QStringLiteral("Close decoration settings (Esc)"));
    m_closeBtn->setStyleSheet(
        QStringLiteral(
            "QPushButton#decoratorPickerClose {"
            "  background: transparent;"
            "  border: 1px solid transparent;"
            "  border-radius: 11px;"
            "  outline: none;"
            "}"
            "QPushButton#decoratorPickerClose[%1=\"true\"]:focus {"
            "  border-color: %2;"
            "}"
            "QPushButton#decoratorPickerClose:hover {"
            "  background-color: rgba(255, 255, 255, 0.15);"
            "}"
            "QPushButton#decoratorPickerClose[%1=\"true\"]:focus:hover {"
            "  border-color: %3;"
            "}")
            .arg(
                QLatin1String(focus_ring::kKeyboardFocusProperty),
                QLatin1String(theme::kFocusRingColor),
                QLatin1String(theme::kFocusRingHoverColor)));
    connect(m_closeBtn, &QPushButton::clicked, this, &QWidget::close);
    headerLayout->addWidget(m_closeBtn);
    mainLayout->addWidget(headerWidget);

    // 2. Library card
    m_libraryFrame = new QFrame(this);
    m_libraryFrame->setObjectName(QStringLiteral("libraryFrame"));
    m_libraryFrame->setStyleSheet(QStringLiteral(
        "QFrame#libraryFrame {"
        "  background-color: #2b2b2b;"
        "  border: 1px solid #3c3c3c;"
        "  border-radius: 8px;"
        "}"));
    auto *libraryLayout = new QVBoxLayout(m_libraryFrame);
    libraryLayout->setContentsMargins(8, 8, 8, 8);
    libraryLayout->setSpacing(6);

    auto *styleTitleLbl = makePaletteLabel(
        m_libraryFrame,
        QStringLiteral("libraryStyleLabel"),
        QStringLiteral("Select Style"),
        QColor(QStringLiteral("#ffffff")),
        8.5,
        QFont::DemiBold);
    libraryLayout->addWidget(styleTitleLbl);

    m_thumbnailContainer = new QWidget(m_libraryFrame);
    m_thumbnailContainer->setObjectName(QStringLiteral("thumbnailContainer"));
    m_thumbnailContainer->setStyleSheet(
        QStringLiteral("QWidget#thumbnailContainer { background: transparent; }"));
    m_thumbnailLayout = new QHBoxLayout(m_thumbnailContainer);
    m_thumbnailLayout->setContentsMargins(2, 4, 2, 4);
    m_thumbnailLayout->setSpacing(8);
    m_thumbnailLayout->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);

    m_scrollArea = new HorizontalPreviewScrollArea(m_libraryFrame);
    m_scrollArea->setObjectName(QStringLiteral("decoratorPreviewScroll"));
    m_scrollArea->setWidgetResizable(true);
    m_scrollArea->setFrameShape(QFrame::NoFrame);
    m_scrollArea->setFocusPolicy(Qt::NoFocus);
    m_scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    m_scrollArea->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scrollArea->setFixedHeight(96);
    m_scrollArea->setStyleSheet(QStringLiteral(
        "QScrollArea#decoratorPreviewScroll { background: transparent; border: none; }"));
    m_scrollArea->horizontalScrollBar()->setObjectName(QStringLiteral("decoratorHScrollBar"));
    m_scrollArea->horizontalScrollBar()->setStyleSheet(QStringLiteral(
        "QScrollBar#decoratorHScrollBar:horizontal {"
        "  background: #1e1e1e;"
        "  height: 6px;"
        "  margin: 0px 4px 1px 4px;"
        "  border-radius: 3px;"
        "}"
        "QScrollBar#decoratorHScrollBar::handle:horizontal {"
        "  background: #555555;"
        "  border-radius: 3px;"
        "  min-width: 28px;"
        "}"
        "QScrollBar#decoratorHScrollBar::handle:horizontal:hover {"
        "  background: #777777;"
        "}"
        "QScrollBar#decoratorHScrollBar::add-line:horizontal,"
        "QScrollBar#decoratorHScrollBar::sub-line:horizontal {"
        "  width: 0px; height: 0px;"
        "}"));
    connect(
        m_scrollArea->horizontalScrollBar(),
        &QScrollBar::valueChanged,
        this,
        [this](int) { loadVisibleThumbnails(); });
    m_scrollArea->setWidget(m_thumbnailContainer);
    libraryLayout->addWidget(m_scrollArea);

    auto *libraryActionsLayout = new QHBoxLayout();
    libraryActionsLayout->setContentsMargins(0, 0, 0, 0);
    libraryActionsLayout->setSpacing(8);

    m_addBtn = new QPushButton(QStringLiteral("Add Custom..."), m_libraryFrame);
    m_addBtn->setObjectName(QStringLiteral("addCustomDecoBtn"));
    m_addBtn->setToolTip(QStringLiteral("Add custom decoration image"));
    m_addBtn->setAccessibleName(QStringLiteral("Add custom decoration"));
    {
        const QIcon raw = utils::createControlIcon(
            QStringLiteral("photo-plus"), QStringLiteral("#ffffff"), 14);
        const auto [padded, sz] = note_widgets::iconWithTextGap(raw, 14, 4);
        m_addBtn->setIcon(padded);
        m_addBtn->setIconSize(sz);
    }
    m_addBtn->setCursor(Qt::PointingHandCursor);
    m_addBtn->setStyleSheet(controlButtonQss(
        QStringLiteral("QPushButton#addCustomDecoBtn"), 8, QStringLiteral("6px 8px"), 8.5));
    connect(m_addBtn, &QPushButton::clicked, this, &DecoratorPickerDialog::onAddCustomClicked);
    libraryActionsLayout->addWidget(m_addBtn, 1);

    m_offBtn = new QPushButton(QStringLiteral("Turn Off"), m_libraryFrame);
    m_offBtn->setObjectName(QStringLiteral("turnOffDecoBtn"));
    m_offBtn->setToolTip(QStringLiteral("Turn off note decoration"));
    m_offBtn->setAccessibleName(QStringLiteral("Turn off decoration"));
    m_offBtn->setCursor(Qt::PointingHandCursor);
    m_offBtn->setStyleSheet(
        QStringLiteral(
            "QPushButton#turnOffDecoBtn {"
            "  background-color: %1;"
            "  color: %2;"
            "  border: 1px solid %3;"
            "  border-radius: 8px;"
            "  padding: 6px 8px;"
            "  font-size: 8.5pt;"
            "  font-weight: 500;"
            "  outline: none;"
            "}"
            "QPushButton#turnOffDecoBtn:hover {"
            "  background-color: %4;"
            "  border-color: %5;"
            "}"
            "QPushButton#turnOffDecoBtn:pressed {"
            "  background-color: %6;"
            "  border-color: %7;"
            "}"
            "QPushButton#turnOffDecoBtn:disabled {"
            "  background-color: %8;"
            "  color: %9;"
            "  border-color: %10;"
            "}"
            "QPushButton#turnOffDecoBtn[%11=\"true\"]:focus {"
            "  border-color: %12;"
            "}"
            "QPushButton#turnOffDecoBtn[%11=\"true\"]:focus:hover {"
            "  border-color: %13;"
            "}")
            .arg(
                QLatin1String(kDangerBg),
                QLatin1String(kDangerText),
                QLatin1String(kDangerBorder),
                QLatin1String(kDangerBgHover),
                QLatin1String(kDangerBorderHover),
                QLatin1String(kDangerBgPressed),
                QLatin1String(kDangerBorderPressed),
                QLatin1String(kDangerDisabledBg),
                QLatin1String(kDangerDisabledText))
            .arg(
                QLatin1String(kDangerDisabledBorder),
                QLatin1String(focus_ring::kKeyboardFocusProperty),
                QLatin1String(theme::kFocusRingColor),
                QLatin1String(theme::kFocusRingHoverColor)));
    connect(m_offBtn, &QPushButton::clicked, this, &DecoratorPickerDialog::onTurnOffClicked);
    libraryActionsLayout->addWidget(m_offBtn, 1);

    libraryLayout->addLayout(libraryActionsLayout);

    auto *libraryHintLbl = makePaletteLabel(
        m_libraryFrame,
        QStringLiteral("libraryImportHint"),
        QStringLiteral("PNG, WebP, SVG, JPG \u00B7 Transparent images blend best"),
        QColor(QStringLiteral("#9a9a9a")),
        7.5);
    libraryHintLbl->setAlignment(Qt::AlignCenter);
    libraryHintLbl->setWordWrap(true);
    libraryLayout->addWidget(libraryHintLbl);

    mainLayout->addWidget(m_libraryFrame);

    // 3. Controls card
    m_controlsFrame = new QFrame(this);
    m_controlsFrame->setObjectName(QStringLiteral("controlsFrame"));
    m_controlsFrame->setStyleSheet(QStringLiteral(
        "QFrame#controlsFrame {"
        "  background-color: #2b2b2b;"
        "  border: 1px solid #3c3c3c;"
        "  border-radius: 8px;"
        "}"));
    auto *ctrlLayout = new QVBoxLayout(m_controlsFrame);
    ctrlLayout->setContentsMargins(8, 8, 8, 8);
    ctrlLayout->setSpacing(10);

    auto [anchorHeader, anchorVal] =
        makeControlHeader(m_controlsFrame, QStringLiteral("anchor"), QStringLiteral("Anchor Position:"));
    m_anchorValLbl = anchorVal;
    m_anchorValLbl->setText(anchorLabel(m_currentAnchor));
    ctrlLayout->addLayout(anchorHeader);

    m_anchorGroup = new QButtonGroup(this);
    m_anchorGroup->setExclusive(true);

    auto *anchorGrid = new QGridLayout();
    anchorGrid->setSpacing(4);
    for (int i = 0; i < static_cast<int>(kAnchorPresets.size()); ++i) {
        const AnchorPreset &p = kAnchorPresets[static_cast<std::size_t>(i)];
        const QString aid = QString::fromUtf8(p.id);
        const QString tip = QString::fromUtf8(p.tip);
        auto *btn = new AnchorCellButton(
            QString::fromUtf8(p.symbol),
            i / 3,
            i % 3,
            [this](int targetIdx) { focusAnchorByIndex(targetIdx); },
            m_controlsFrame);
        btn->setObjectName(QStringLiteral("anchorCellBtn"));
        btn->setFixedSize(26, 26);
        btn->setCheckable(true);
        btn->setToolTip(tip);
        btn->setAccessibleName(tip);
        btn->setFocusPolicy(Qt::StrongFocus);
        btn->setCursor(Qt::PointingHandCursor);
        m_anchorGroup->addButton(btn, i);
        connect(btn, &QPushButton::clicked, this, [this, aid]() { onAnchorClicked(aid); });
        m_anchorButtons[aid] = btn;
        anchorGrid->addWidget(btn, i / 3, i % 3);
    }
    ctrlLayout->addLayout(anchorGrid);
    refreshAnchorButtons();

    auto [sizeHeader, sizeVal] =
        makeControlHeader(m_controlsFrame, QStringLiteral("resize"), QStringLiteral("Size:"));
    m_sizeValLbl = sizeVal;
    const int sizePct = static_cast<int>(std::llround(m_currentSize * 100.0));
    m_sizeValLbl->setText(QStringLiteral("%1%").arg(sizePct));
    ctrlLayout->addLayout(sizeHeader);

    m_sizeSlider = new widgets::WashiSlider(Qt::Horizontal, m_controlsFrame);
    m_sizeSlider->setObjectName(QStringLiteral("decoratorSizeSlider"));
    m_sizeSlider->setRange(
        static_cast<int>(std::llround(config::kMinDecoratorSize * 100.0)),
        static_cast<int>(std::llround(config::kMaxDecoratorSize * 100.0)));
    m_sizeSlider->setValue(sizePct);
    m_sizeSlider->setAccessibleName(QStringLiteral("Decoration size"));
    connect(
        m_sizeSlider,
        &QSlider::valueChanged,
        this,
        &DecoratorPickerDialog::onSizeSliderChanged);
    ctrlLayout->addWidget(m_sizeSlider);

    auto [opacityHeader, opacityVal] =
        makeControlHeader(m_controlsFrame, QStringLiteral("opacity"), QStringLiteral("Opacity:"));
    m_opacityValLbl = opacityVal;
    const int opacityPct = static_cast<int>(std::llround(m_currentOpacity * 100.0));
    m_opacityValLbl->setText(QStringLiteral("%1%").arg(opacityPct));
    ctrlLayout->addLayout(opacityHeader);

    m_opacitySlider = new widgets::WashiSlider(Qt::Horizontal, m_controlsFrame);
    m_opacitySlider->setObjectName(QStringLiteral("decoratorOpacitySlider"));
    m_opacitySlider->setRange(
        static_cast<int>(std::llround(config::kMinDecoratorOpacity * 100.0)),
        static_cast<int>(std::llround(config::kMaxDecoratorOpacity * 100.0)));
    m_opacitySlider->setValue(opacityPct);
    m_opacitySlider->setAccessibleName(QStringLiteral("Decoration opacity"));
    connect(
        m_opacitySlider,
        &QSlider::valueChanged,
        this,
        &DecoratorPickerDialog::onOpacitySliderChanged);
    ctrlLayout->addWidget(m_opacitySlider);

    // Flip buttons inside controls section flow
    auto *flipLayout = new QHBoxLayout();
    flipLayout->setContentsMargins(0, 0, 0, 0);
    flipLayout->setSpacing(8);

    m_flipHBtn = new QPushButton(QStringLiteral("Horizontal"), m_controlsFrame);
    m_flipHBtn->setObjectName(QStringLiteral("flipHBtn"));
    m_flipHBtn->setCheckable(true);
    m_flipHBtn->setAccessibleName(QStringLiteral("Flip decoration horizontally"));
    m_flipHBtn->setCursor(Qt::PointingHandCursor);
    connect(m_flipHBtn, &QPushButton::clicked, this, &DecoratorPickerDialog::toggleFlipH);
    flipLayout->addWidget(m_flipHBtn, 1);

    m_flipVBtn = new QPushButton(QStringLiteral("Vertical"), m_controlsFrame);
    m_flipVBtn->setObjectName(QStringLiteral("flipVBtn"));
    m_flipVBtn->setCheckable(true);
    m_flipVBtn->setAccessibleName(QStringLiteral("Flip decoration vertically"));
    m_flipVBtn->setCursor(Qt::PointingHandCursor);
    connect(m_flipVBtn, &QPushButton::clicked, this, &DecoratorPickerDialog::toggleFlipV);
    flipLayout->addWidget(m_flipVBtn, 1);

    ctrlLayout->addLayout(flipLayout);
    mainLayout->addWidget(m_controlsFrame);
    refreshFlipButtons();

    refreshThumbnailsWithFocus({}, ThumbnailScrollMode::EnsureSelected);
    m_pendingInitialScroll = true;
    syncControlsEnabled();
}

QString DecoratorPickerDialog::anchorLabel(const QString &anchorId) {
    for (const AnchorPreset &p : kAnchorPresets) {
        if (anchorId == QLatin1String(p.id)) {
            return QString::fromUtf8(p.tip);
        }
    }
    return QStringLiteral("Bottom-Right");
}

void DecoratorPickerDialog::refreshAnchorButtons() {
    if (const auto it = m_anchorButtons.find(m_currentAnchor);
        it != m_anchorButtons.end() && it->second && !it->second->isChecked()) {
        it->second->setChecked(true);
    }
    for (const auto &[aid, btn] : m_anchorButtons) {
        if (!btn) {
            continue;
        }
        const bool selected = (aid == m_currentAnchor);
        const QString qss = controlButtonQss(
            QStringLiteral("QPushButton#anchorCellBtn"),
            4,
            QStringLiteral("0px"),
            std::nullopt,
            selected,
            QStringLiteral("#cccccc"));
        if (btn->styleSheet() != qss) {
            btn->setStyleSheet(qss);
        }
    }
}

void DecoratorPickerDialog::refreshFlipButtons() {
    const std::array<std::tuple<QPushButton *, bool, const char *, const char *>, 2> items = {{
        {m_flipHBtn, m_currentFlipH, "flip-horizontal", "QPushButton#flipHBtn"},
        {m_flipVBtn, m_currentFlipV, "flip-vertical", "QPushButton#flipVBtn"},
    }};
    for (const auto &[btn, active, iconName, selector] : items) {
        if (!btn) {
            continue;
        }
        btn->setChecked(active);
        const QIcon raw = utils::createControlIcon(
            QLatin1String(iconName),
            active ? QLatin1String(kRowIconActive) : QLatin1String(kRowIconColor),
            kRowIconPx,
            QLatin1String(kRowIconActive));
        const auto [padded, sz] = note_widgets::iconWithTextGap(raw, kRowIconPx, kRowIconGap);
        btn->setIcon(padded);
        btn->setIconSize(sz);
        btn->setStyleSheet(controlButtonQss(
            QLatin1String(selector),
            8,
            QStringLiteral("6px 8px"),
            8.5,
            active,
            QStringLiteral("#cccccc")));
    }
}

void DecoratorPickerDialog::syncControlsEnabled() {
    const bool enabled = (m_currentDecoratorId != QLatin1String("none"));
    if (m_controlsFrame) {
        m_controlsFrame->setEnabled(enabled);
    }
    if (m_flipHBtn) {
        m_flipHBtn->setEnabled(enabled);
    }
    if (m_flipVBtn) {
        m_flipVBtn->setEnabled(enabled);
    }
    if (m_offBtn) {
        m_offBtn->setEnabled(enabled);
        const QIcon raw = utils::createControlIcon(
            QStringLiteral("photo-off"),
            QLatin1String(enabled ? kDangerText : kDangerDisabledIconBase),
            14);
        const auto [padded, sz] = note_widgets::iconWithTextGap(raw, 14, 4);
        m_offBtn->setIcon(padded);
        m_offBtn->setIconSize(sz);
    }
}

void DecoratorPickerDialog::onAnchorClicked(const QString &anchorId) {
    if (m_currentAnchor == anchorId) {
        if (const auto it = m_anchorButtons.find(anchorId);
            it != m_anchorButtons.end() && it->second && !it->second->isChecked()) {
            it->second->setChecked(true);
        }
        return;
    }
    m_currentAnchor = anchorId;
    m_anchorValLbl->setText(anchorLabel(anchorId));
    refreshAnchorButtons();
    emitConfigChange();
}

void DecoratorPickerDialog::onSizeSliderChanged(int val) {
    m_currentSize = val / 100.0;
    m_sizeValLbl->setText(QStringLiteral("%1%").arg(val));
    emitConfigChange();
}

void DecoratorPickerDialog::onOpacitySliderChanged(int val) {
    m_currentOpacity = val / 100.0;
    m_opacityValLbl->setText(QStringLiteral("%1%").arg(val));
    emitConfigChange();
}

void DecoratorPickerDialog::toggleFlipH() {
    m_currentFlipH = !m_currentFlipH;
    refreshFlipButtons();
    emitConfigChange();
}

void DecoratorPickerDialog::toggleFlipV() {
    m_currentFlipV = !m_currentFlipV;
    refreshFlipButtons();
    emitConfigChange();
}

void DecoratorPickerDialog::emitConfigChange() {
    emit configChanged(
        m_currentDecoratorId,
        m_currentSize,
        m_currentOpacity,
        m_currentAnchor,
        m_currentFlipH,
        m_currentFlipV);
}

DecoratorThumbnailCard *DecoratorPickerDialog::syncThumbnailSelection() {
    DecoratorThumbnailCard *selectedCard = nullptr;
    for (DecoratorThumbnailCard *card : m_cards) {
        if (!card) {
            continue;
        }
        const bool isSel = (card->decoratorId() == m_currentDecoratorId);
        card->setSelected(isSel);
        if (isSel) {
            selectedCard = card;
        }
    }
    return selectedCard;
}

void DecoratorPickerDialog::refreshThumbnails() {
    refreshThumbnailsWithFocus({}, ThumbnailScrollMode::PreserveScroll);
}

void DecoratorPickerDialog::cancelBackgroundThumbnails() {
    ++m_thumbLoadGen;
    if (m_thumbWorker) {
        m_thumbWorker->reset(m_thumbLoadGen);
    }
}

void DecoratorPickerDialog::enqueueThumbnailJob(
    DecoratorThumbnailCard *card, bool prioritizeFront) {
    if (!card || !m_thumbWorker || card->imagePath().isEmpty()) {
        return;
    }
    if (card->imagePath().endsWith(QLatin1String(".svg"), Qt::CaseInsensitive)) {
        return;
    }
    const double dpr = normalizedThumbDpr(card);
    const int physPx = thumbPhysPx(dpr);
    ThumbnailWorker::Job job;
    job.gen = m_thumbLoadGen;
    job.card = card;
    job.cardKey = card;
    job.sourcePath = card->imagePath();
    job.thumbCachePath = decorators::cachedDecoratorThumbnailPath(job.sourcePath, physPx);
    job.scaledCachePath =
        decorators::cachedScaledDecoratorPath(job.sourcePath, decorators::kMaxDecoratorCachePx);
    job.cachedSourceHint = NoteDecorator::cachedSourceImage(job.sourcePath);
    job.physPx = physPx;
    job.dpr = dpr;
    m_thumbWorker->enqueue(std::move(job), prioritizeFront);
}

void DecoratorPickerDialog::loadVisibleThumbnails() {
    if (!m_scrollArea || !m_scrollArea->viewport()) {
        return;
    }
    QWidget *viewport = m_scrollArea->viewport();
    const QRect expandedViewport = viewport->rect().adjusted(-80, 0, 80, 0);
    for (DecoratorThumbnailCard *card : m_cards) {
        if (!card) {
            continue;
        }
        const double dpr = normalizedThumbDpr(card);
        if (card->hasThumbnailForDpr(dpr)) {
            continue;
        }
        const QRect cardRect(card->mapTo(viewport, QPoint(0, 0)), card->size());
        if (!cardRect.intersects(expandedViewport)) {
            continue;
        }
        const QString &path = card->imagePath();
        const int physPx = thumbPhysPx(dpr);
        const bool isSvg = path.endsWith(QLatin1String(".svg"), Qt::CaseInsensitive);
        const bool hasRamSource = !NoteDecorator::cachedSourceImage(path).isNull();
        const QString thumbPath =
            isSvg ? QString() : decorators::cachedDecoratorThumbnailPath(path, physPx);
        const bool hasDiskThumb = !thumbPath.isEmpty() && QFileInfo::exists(thumbPath);
        if (isSvg || hasRamSource || hasDiskThumb || path.isEmpty() || !QFile::exists(path)) {
            card->ensureThumbnailLoaded();
        } else {
            enqueueThumbnailJob(card, true);
        }
    }
}

void DecoratorPickerDialog::scheduleDeferredThumbnails() {
    if (!m_thumbWorker || m_cards.isEmpty()) {
        return;
    }
    int centerX = 0;
    if (m_scrollArea && m_scrollArea->viewport() && m_scrollArea->horizontalScrollBar()) {
        centerX = m_scrollArea->horizontalScrollBar()->value() +
                  m_scrollArea->viewport()->width() / 2;
    }
    struct Candidate {
        DecoratorThumbnailCard *card = nullptr;
        int distance = 0;
    };
    std::vector<Candidate> pending;
    pending.reserve(static_cast<std::size_t>(m_cards.size()));
    for (DecoratorThumbnailCard *card : m_cards) {
        if (!card) {
            continue;
        }
        const double dpr = normalizedThumbDpr(card);
        if (card->hasThumbnailForDpr(dpr)) {
            continue;
        }
        if (card->imagePath().endsWith(QLatin1String(".svg"), Qt::CaseInsensitive)) {
            continue;
        }
        const int dist = std::abs(card->geometry().center().x() - centerX);
        pending.push_back(Candidate{card, dist});
    }
    std::stable_sort(
        pending.begin(),
        pending.end(),
        [](const Candidate &a, const Candidate &b) { return a.distance < b.distance; });
    for (const Candidate &item : pending) {
        enqueueThumbnailJob(item.card, false);
    }
}

void DecoratorPickerDialog::refreshThumbnailsWithFocus(
    const QString &focusModality, ThumbnailScrollMode scrollMode) {
    cancelBackgroundThumbnails();
    const int savedScrollX =
        (m_scrollArea && m_scrollArea->horizontalScrollBar())
            ? m_scrollArea->horizontalScrollBar()->value()
            : 0;

    if (m_thumbnailContainer) {
        m_thumbnailContainer->setUpdatesEnabled(false);
    }

    m_cards.clear();
    while (m_thumbnailLayout->count() > 0) {
        QLayoutItem *item = m_thumbnailLayout->takeAt(0);
        if (QWidget *w = item->widget()) {
            w->setParent(nullptr);
            w->deleteLater();
        }
        delete item;
    }

    const QList<decorators::DecoratorInfo> allDecorators = decorators::listAllDecorators();
    const int n = static_cast<int>(allDecorators.size());
    constexpr int kEagerSpan = 5;
    int eagerStart = 0;
    int eagerEnd = std::min(n - 1, kEagerSpan - 1);
    if (n > 0) {
        if (scrollMode == ThumbnailScrollMode::EnsureSelected) {
            int selIdx = 0;
            for (int i = 0; i < n; ++i) {
                if (allDecorators.at(i).id == m_currentDecoratorId) {
                    selIdx = i;
                    break;
                }
            }
            if (selIdx < kEagerSpan) {
                eagerStart = 0;
                eagerEnd = std::min(n - 1, kEagerSpan - 1);
            } else {
                eagerStart = std::max(0, selIdx - (kEagerSpan - 1));
                eagerEnd = std::min(n - 1, selIdx + 1);
            }
        } else {
            constexpr int kCardStepPx = 80;
            const int firstVis = std::clamp(savedScrollX / kCardStepPx, 0, n - 1);
            eagerStart = std::max(0, firstVis - 1);
            eagerEnd = std::min(n - 1, firstVis + kEagerSpan);
        }
        QDir().mkpath(decorators::getDecoratorThumbnailCacheDir());
    }

    DecoratorThumbnailCard *selectedCard = nullptr;
    QList<QWidget *> stops;
    for (int idx = 0; idx < n; ++idx) {
        const auto &info = allDecorators.at(idx);
        const bool isSel = (info.id == m_currentDecoratorId);
        const bool defer = (idx < eagerStart || idx > eagerEnd);
        auto *card = new DecoratorThumbnailCard(
            info.id,
            info.path,
            isSel,
            info.isCustom,
            m_previewBgColor.name(),
            m_thumbnailContainer,
            defer);
        connect(card, &DecoratorThumbnailCard::clicked, this, &DecoratorPickerDialog::onDecoratorPicked);
        connect(
            card,
            &DecoratorThumbnailCard::deleteRequested,
            this,
            &DecoratorPickerDialog::onDeleteCustomDecorator);
        connect(
            card,
            &DecoratorThumbnailCard::navigateRequested,
            this,
            [this, card](int delta) { focusAdjacentCard(card, delta); });
        m_thumbnailLayout->addWidget(card);
        if (m_thumbnailContainer && m_thumbnailContainer->isVisible()) {
            card->show();
        }
        m_cards.append(card);
        stops.append(card);
        if (info.isCustom && card->deleteButton()) {
            stops.append(card->deleteButton());
        }
        if (isSel) {
            selectedCard = card;
        }
    }

    if (m_closeBtn && m_addBtn) {
        if (!stops.isEmpty()) {
            QWidget *prev = m_closeBtn;
            for (QWidget *stop : stops) {
                QWidget::setTabOrder(prev, stop);
                prev = stop;
            }
            QWidget::setTabOrder(prev, m_addBtn);
        } else {
            QWidget::setTabOrder(m_closeBtn, m_addBtn);
        }
        if (m_offBtn) {
            QWidget::setTabOrder(m_addBtn, m_offBtn);
        }
    }

    if (m_thumbnailLayout) {
        m_thumbnailLayout->invalidate();
        m_thumbnailLayout->activate();
    }
    if (m_thumbnailContainer) {
        const QSize hint =
            m_thumbnailLayout ? m_thumbnailLayout->sizeHint() : m_thumbnailContainer->sizeHint();
        const int targetW = std::max(
            hint.width(),
            m_scrollArea ? m_scrollArea->viewport()->width() : 0);
        const int targetH =
            m_scrollArea ? m_scrollArea->viewport()->height() : hint.height();
        if (targetW > 0 && targetH > 0) {
            m_thumbnailContainer->resize(targetW, targetH);
        } else {
            m_thumbnailContainer->adjustSize();
        }
        if (m_thumbnailLayout) {
            m_thumbnailLayout->activate();
        }
        m_thumbnailContainer->setUpdatesEnabled(true);
    }

    if (selectedCard) {
        if (focusModality == QLatin1String("keyboard")) {
            selectedCard->setFocus(Qt::TabFocusReason);
        } else if (focusModality == QLatin1String("mouse")) {
            selectedCard->setFocus(Qt::MouseFocusReason);
        }
    }

    if ((scrollMode == ThumbnailScrollMode::EnsureSelected ||
         focusModality == QLatin1String("keyboard")) &&
        selectedCard && m_scrollArea) {
        if (isVisible()) {
            m_scrollArea->ensureWidgetVisible(selectedCard, 4, 0);
        } else {
            m_pendingInitialScroll = true;
        }
    } else if (
        scrollMode == ThumbnailScrollMode::PreserveScroll && m_scrollArea &&
        m_scrollArea->horizontalScrollBar()) {
        QScrollBar *hBar = m_scrollArea->horizontalScrollBar();
        hBar->setValue(std::clamp(savedScrollX, hBar->minimum(), hBar->maximum()));
    }
    decorators::releaseTemporaryImageHeap();
    if (isVisible()) {
        loadVisibleThumbnails();
        scheduleDeferredThumbnails();
    }
}

void DecoratorPickerDialog::selectDecorator(const QString &decoratorId) {
    m_pendingInitialScroll = false;
    m_currentDecoratorId = decorators::normalizeDecoratorId(decoratorId);
    m_currentFlipH = false;
    m_currentFlipV = false;
    refreshFlipButtons();
    syncControlsEnabled();
    if (m_currentDecoratorId == QLatin1String("none")) {
        syncThumbnailSelection();
    } else if (DecoratorThumbnailCard *selectedCard = syncThumbnailSelection()) {
        if (m_scrollArea) {
            if (isVisible()) {
                m_scrollArea->ensureWidgetVisible(selectedCard, 4, 0);
            } else {
                m_pendingInitialScroll = true;
            }
        }
        selectedCard->ensureThumbnailLoaded();
        if (isVisible()) {
            loadVisibleThumbnails();
        }
    } else {
        refreshThumbnailsWithFocus({}, ThumbnailScrollMode::EnsureSelected);
    }
    emit decoratorSelected(m_currentDecoratorId);
    emitConfigChange();
}

void DecoratorPickerDialog::deleteCustomById(const QString &decoratorId) {
    onDeleteCustomDecorator(decoratorId);
}

void DecoratorPickerDialog::onDecoratorPicked(const QString &decoratorId) {
    m_pendingInitialScroll = false;
    m_currentDecoratorId = decorators::normalizeDecoratorId(decoratorId);
    m_currentFlipH = false;
    m_currentFlipV = false;
    refreshFlipButtons();
    syncControlsEnabled();
    if (DecoratorThumbnailCard *selectedCard = syncThumbnailSelection()) {
        if (m_scrollArea) {
            m_scrollArea->ensureWidgetVisible(selectedCard, 0, 0);
        }
        selectedCard->ensureThumbnailLoaded();
        if (isVisible()) {
            loadVisibleThumbnails();
        }
    } else {
        QString focusModality;
        if (qobject_cast<DecoratorThumbnailCard *>(sender())) {
            focusModality = focus_ring::keyboardNavigationActive()
                                ? QStringLiteral("keyboard")
                                : QStringLiteral("mouse");
        }
        refreshThumbnailsWithFocus(focusModality, ThumbnailScrollMode::EnsureSelected);
    }
    emit decoratorSelected(m_currentDecoratorId);
    emitConfigChange();
}

void DecoratorPickerDialog::onTurnOffClicked() {
    m_pendingInitialScroll = false;
    m_currentDecoratorId = QStringLiteral("none");
    m_currentFlipH = false;
    m_currentFlipV = false;
    refreshFlipButtons();
    syncControlsEnabled();
    syncThumbnailSelection();
    emit decoratorSelected(QStringLiteral("none"));
    emitConfigChange();
    close();
}

void DecoratorPickerDialog::onAddCustomClicked() {
    ModalChildGuard modalGuard(this);
    const QString filePath = file_picker::chooseImageFile(
        this, QStringLiteral("Select Decorator Image"), QDir::homePath());
    if (filePath.isEmpty()) {
        return;
    }
    const std::optional<QString> newId = decorators::importCustomDecorator(filePath);
    if (newId.has_value()) {
        selectDecorator(*newId);
        return;
    }

    QMessageBox msg(this);
    msg.setObjectName(QStringLiteral("decoratorInvalidImageDialog"));
    theme::pinPalette(&msg);
    msg.setWindowTitle(QStringLiteral("Invalid Image"));
    msg.setText(QStringLiteral(
        "The selected file could not be imported as a decorator. "
        "Please ensure it is a valid image under 10MB."));
    msg.setIconPixmap(utils::iconPixmap(
        QStringLiteral("alert-triangle"),
        QStringLiteral("#f5b942"),
        28,
        0.0,
        devicePixelRatioF()));
    msg.setStandardButtons(QMessageBox::Ok);
    msg.exec();
}

bool DecoratorPickerDialog::confirmDeleteCustomDecorator(
    const QString &decoratorId, int noteCount) {
    ModalChildGuard modalGuard(this);
    if (m_deleteConfirmCallback) {
        return m_deleteConfirmCallback(decoratorId, noteCount);
    }

    QMessageBox msg(this);
    msg.setObjectName(QStringLiteral("deleteDecoratorDialog"));
    theme::pinPalette(&msg);
    msg.setWindowTitle(QStringLiteral("Delete Sticker"));
    const QString body =
        (noteCount == 1)
            ? QStringLiteral(
                  "This sticker is currently used by 1 note.\n"
                  "Deleting it will remove the sticker from that note.")
            : QStringLiteral(
                  "This sticker is currently used by %1 notes.\n"
                  "Deleting it will remove the sticker from those notes.")
                  .arg(noteCount);
    msg.setText(body);
    msg.setIconPixmap(utils::iconPixmap(
        QStringLiteral("alert-triangle"),
        QStringLiteral("#f5b942"),
        28,
        0.0,
        devicePixelRatioF()));
    QPushButton *deleteBtn =
        msg.addButton(QStringLiteral("Delete"), QMessageBox::DestructiveRole);
    deleteBtn->setObjectName(QStringLiteral("confirmDeleteDecoratorBtn"));
    QPushButton *cancelBtn = msg.addButton(QMessageBox::Cancel);
    msg.setDefaultButton(cancelBtn);
    msg.setStyleSheet(QStringLiteral(
        "QMessageBox#deleteDecoratorDialog {"
        "  background-color: #2b2b2b;"
        "  color: #ffffff;"
        "}"
        "QMessageBox#deleteDecoratorDialog QPushButton {"
        "  background-color: #3d3d3d;"
        "  color: #ffffff;"
        "  border: 1px solid #505050;"
        "  border-radius: 4px;"
        "  padding: 6px 16px;"
        "  min-width: 68px;"
        "}"
        "QMessageBox#deleteDecoratorDialog QPushButton:hover {"
        "  background-color: #4a4a4a;"
        "}"
        "QMessageBox#deleteDecoratorDialog QPushButton#confirmDeleteDecoratorBtn {"
        "  background-color: #3a2424;"
        "  color: #e57373;"
        "  border-color: #5a3030;"
        "}"
        "QMessageBox#deleteDecoratorDialog QPushButton#confirmDeleteDecoratorBtn:hover {"
        "  background-color: #432626;"
        "  border-color: #943e3e;"
        "  color: #ffffff;"
        "}"));
    msg.exec();
    return msg.clickedButton() == deleteBtn;
}

void DecoratorPickerDialog::onDeleteCustomDecorator(const QString &decoratorId) {
    const bool keyboardDelete = focus_ring::keyboardNavigationActive();
    const auto db = storage::getDb();
    const int usageCount = db ? db->countNotesUsingDecorator(decoratorId) : 0;
    if (usageCount > 0 && !confirmDeleteCustomDecorator(decoratorId, usageCount)) {
        return;
    }

    const QString imagePath = decorators::getDecoratorImagePath(decoratorId);
    if (!decorators::deleteCustomDecorator(decoratorId)) {
        return;
    }
    NoteDecorator::evictFromCache(imagePath);
    if (db) {
        db->clearDecorator(decoratorId);
    }

    if (m_currentDecoratorId == decoratorId) {
        m_currentDecoratorId = QStringLiteral("none");
        m_currentFlipH = false;
        m_currentFlipV = false;
        refreshFlipButtons();
        syncControlsEnabled();
        emit decoratorSelected(m_currentDecoratorId);
        emitConfigChange();
    }
    emit customDecoratorDeleted(decoratorId);
    m_pendingInitialScroll = false;
    refreshThumbnailsWithFocus(
        keyboardDelete ? QStringLiteral("keyboard") : QString(),
        ThumbnailScrollMode::PreserveScroll);
}

void DecoratorPickerDialog::focusAdjacentCard(
    DecoratorThumbnailCard *fromCard, int delta) {
    if (!fromCard || m_cards.isEmpty()) {
        return;
    }
    const qsizetype idx = m_cards.indexOf(fromCard);
    if (idx < 0) {
        return;
    }
    const qsizetype nextIdx = idx + delta;
    if (nextIdx < 0 || nextIdx >= m_cards.size()) {
        return;
    }
    DecoratorThumbnailCard *nextCard = m_cards.at(nextIdx);
    if (!nextCard) {
        return;
    }
    focus_ring::setKeyboardNavigation(true);
    nextCard->setFocus(Qt::TabFocusReason);
    if (m_scrollArea) {
        m_scrollArea->ensureWidgetVisible(nextCard, 4, 0);
    }
}

void DecoratorPickerDialog::focusAnchorByIndex(int index) {
    if (index < 0 || index >= static_cast<int>(kAnchorPresets.size())) {
        return;
    }
    const QString aid =
        QString::fromUtf8(kAnchorPresets[static_cast<std::size_t>(index)].id);
    const auto it = m_anchorButtons.find(aid);
    if (it == m_anchorButtons.end() || !it->second || !it->second->isEnabled()) {
        return;
    }
    focus_ring::setKeyboardNavigation(true);
    it->second->setFocus(Qt::TabFocusReason);
    onAnchorClicked(aid);
}

void DecoratorPickerDialog::installOutsideDismissTracking() {
    m_isClosing = false;
    m_dismissedExternally = false;
    m_pendingOutsidePress = false;
    m_suppressNullFocusUntil =
        isFocusWithinFamily()
            ? std::chrono::steady_clock::time_point{}
            : (std::chrono::steady_clock::now() + std::chrono::milliseconds(kNullFocusGraceMs));
    if (!m_outsideTrackingInstalled && qApp) {
        qApp->installEventFilter(this);
        m_focusWindowConn = connect(
            qApp,
            &QGuiApplication::focusWindowChanged,
            this,
            &DecoratorPickerDialog::onAppFocusWindowChanged);
        m_appStateConn = connect(
            qApp,
            &QGuiApplication::applicationStateChanged,
            this,
            &DecoratorPickerDialog::onAppStateChanged);
        m_outsideTrackingInstalled = true;
    }
}

void DecoratorPickerDialog::removeOutsideDismissTracking() {
    if (m_outsideDismissTimer) {
        m_outsideDismissTimer->stop();
    }
    if (m_systemMoveTimer) {
        m_systemMoveTimer->stop();
    }
    m_pendingOutsidePress = false;
    m_systemMoveActive = false;
    if (m_outsideTrackingInstalled) {
        m_outsideTrackingInstalled = false;
        disconnect(m_focusWindowConn);
        m_focusWindowConn = {};
        disconnect(m_appStateConn);
        m_appStateConn = {};
        if (qApp) {
            qApp->removeEventFilter(this);
        }
    }
}

void DecoratorPickerDialog::scheduleOutsideDismissCheck() {
    if (!isVisible() || m_isClosing || m_modalChildDepth > 0 || !m_outsideDismissTimer) {
        return;
    }
    m_outsideDismissTimer->start();
}

void DecoratorPickerDialog::dismissFromOutside() {
    if (m_isClosing || !isVisible()) {
        return;
    }
    m_dismissedExternally = true;
    close();
}

bool DecoratorPickerDialog::isWidgetInFamily(QWidget *widget) const {
    if (!widget) {
        return false;
    }
    for (QWidget *curr = widget; curr != nullptr; curr = curr->parentWidget()) {
        if (curr == this) {
            return true;
        }
    }
    if (m_ownerNote && m_ownerNote->widgetBelongsToNote(widget)) {
        return true;
    }
    if (QWidget *topWin = widget->window()) {
        if (isWindowInFamily(topWin->windowHandle())) {
            return true;
        }
    }
    return false;
}

bool DecoratorPickerDialog::isWindowInFamily(QWindow *window) const {
    if (!window) {
        return false;
    }
    QWindow *selfHandle = windowHandle();
    for (QWindow *curr = window; curr != nullptr; curr = curr->transientParent()) {
        if (selfHandle && curr == selfHandle) {
            return true;
        }
    }
    if (m_ownerNote && m_ownerNote->windowBelongsToNote(window)) {
        return true;
    }
    return false;
}

bool DecoratorPickerDialog::isFocusWithinFamily() const {
    if (isActiveWindow()) {
        return true;
    }
    if (m_ownerNote && m_ownerNote->isActiveWindow()) {
        return true;
    }
    if (isWidgetInFamily(QApplication::activePopupWidget())) {
        return true;
    }
    if (isWidgetInFamily(QApplication::activeModalWidget())) {
        return true;
    }
    if (isWidgetInFamily(QApplication::activeWindow())) {
        return true;
    }
    if (QWindow *fw = (qApp ? qApp->focusWindow() : nullptr); fw && isWindowInFamily(fw)) {
        return true;
    }
    return false;
}

bool DecoratorPickerDialog::isActivelyInteracting() const {
    return m_isDragging || m_systemMoveActive ||
           (m_ownerNote && m_ownerNote->isActivelyResizingOrMoving());
}

bool DecoratorPickerDialog::eventFilter(QObject *obj, QEvent *event) {
    if (m_outsideTrackingInstalled && isVisible() && !m_isClosing && m_modalChildDepth == 0 &&
        event && event->type() == QEvent::MouseButtonPress) {
        if (auto *w = qobject_cast<QWidget *>(obj)) {
            if (isWidgetInFamily(w)) {
                m_pendingOutsidePress = false;
                if (m_outsideDismissTimer) {
                    m_outsideDismissTimer->stop();
                }
            } else {
                m_pendingOutsidePress = true;
                QMetaObject::invokeMethod(
                    this, &DecoratorPickerDialog::checkOutsideDismiss, Qt::QueuedConnection);
            }
        }
    }
    return QWidget::eventFilter(obj, event);
}

void DecoratorPickerDialog::changeEvent(QEvent *event) {
    QWidget::changeEvent(event);
    if (event && event->type() == QEvent::ActivationChange) {
        if (isActiveWindow()) {
            m_suppressNullFocusUntil = {};
            m_pendingOutsidePress = false;
            if (m_outsideDismissTimer) {
                m_outsideDismissTimer->stop();
            }
        } else if (isVisible() && !m_isClosing && m_modalChildDepth == 0) {
            const QWindow *fw = qApp ? qApp->focusWindow() : nullptr;
            if (std::chrono::steady_clock::now() >= m_suppressNullFocusUntil ||
                (fw && !isWindowInFamily(const_cast<QWindow *>(fw)))) {
                scheduleOutsideDismissCheck();
            }
        }
    }
}

void DecoratorPickerDialog::onAppFocusWindowChanged(QWindow *window) {
    if (!isVisible() || m_isClosing || m_modalChildDepth > 0) {
        return;
    }
    if (window && isWindowInFamily(window)) {
        m_suppressNullFocusUntil = {};
        m_pendingOutsidePress = false;
        if (m_outsideDismissTimer) {
            m_outsideDismissTimer->stop();
        }
        return;
    }
    if (!window && std::chrono::steady_clock::now() < m_suppressNullFocusUntil) {
        return;
    }
    scheduleOutsideDismissCheck();
}

void DecoratorPickerDialog::onAppStateChanged(Qt::ApplicationState state) {
    if (!isVisible() || m_isClosing || m_modalChildDepth > 0) {
        return;
    }
    if (state == Qt::ApplicationActive) {
        if (isFocusWithinFamily()) {
            m_suppressNullFocusUntil = {};
            m_pendingOutsidePress = false;
            if (m_outsideDismissTimer) {
                m_outsideDismissTimer->stop();
            }
        }
        return;
    }
    if (std::chrono::steady_clock::now() < m_suppressNullFocusUntil) {
        return;
    }
    scheduleOutsideDismissCheck();
}

void DecoratorPickerDialog::checkOutsideDismiss() {
    if (!isVisible() || m_isClosing || m_modalChildDepth > 0) {
        return;
    }
    if (m_pendingOutsidePress) {
        m_pendingOutsidePress = false;
        dismissFromOutside();
        return;
    }
    if (isActivelyInteracting()) {
        scheduleOutsideDismissCheck();
        return;
    }
    if (isFocusWithinFamily()) {
        return;
    }
    dismissFromOutside();
}

void DecoratorPickerDialog::onSystemMoveSettled() {
    m_systemMoveActive = false;
    if (isVisible() && !m_isClosing && m_modalChildDepth == 0 && !isFocusWithinFamily()) {
        scheduleOutsideDismissCheck();
    }
}

void DecoratorPickerDialog::paintEvent(QPaintEvent *event) {
    Q_UNUSED(event);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setBrush(QColor(QLatin1String(theme::kChromePanelColor)));
    painter.setPen(QPen(QColor(QLatin1String(theme::kChromePanelBorder)), 1.0));
    painter.drawRoundedRect(
        QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5),
        theme::kChromePanelRadius,
        theme::kChromePanelRadius);
}

void DecoratorPickerDialog::mousePressEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton) {
        if (QWindow *wh = windowHandle()) {
            m_systemMoveActive = true;
            if (m_systemMoveTimer) {
                m_systemMoveTimer->start();
            }
            if (wh->startSystemMove()) {
                event->accept();
                return;
            }
            m_systemMoveActive = false;
            if (m_systemMoveTimer) {
                m_systemMoveTimer->stop();
            }
        }
        m_isDragging = true;
        m_dragStartPos = event->globalPosition().toPoint();
        m_dragStartGeo = pos();
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void DecoratorPickerDialog::mouseMoveEvent(QMouseEvent *event) {
    if (m_isDragging) {
        move(m_dragStartGeo + (event->globalPosition().toPoint() - m_dragStartPos));
        event->accept();
        return;
    }
    QWidget::mouseMoveEvent(event);
}

void DecoratorPickerDialog::mouseReleaseEvent(QMouseEvent *event) {
    if (m_isDragging) {
        m_isDragging = false;
        event->accept();
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

void DecoratorPickerDialog::moveEvent(QMoveEvent *event) {
    QWidget::moveEvent(event);
    if (m_systemMoveActive && m_systemMoveTimer) {
        m_systemMoveTimer->start();
    }
}

void DecoratorPickerDialog::keyPressEvent(QKeyEvent *event) {
    if (event->key() == Qt::Key_Escape) {
        close();
        event->accept();
        return;
    }
    QWidget::keyPressEvent(event);
}

void DecoratorPickerDialog::showEvent(QShowEvent *event) {
    QWidget::showEvent(event);
    installOutsideDismissTracking();
    QPointer<DecoratorPickerDialog> self(this);
    QTimer::singleShot(0, this, [self]() {
        if (!self) {
            return;
        }
        if (self->m_pendingInitialScroll) {
            self->m_pendingInitialScroll = false;
            if (self->m_thumbnailLayout) {
                self->m_thumbnailLayout->activate();
            }
            if (self->m_scrollArea) {
                for (DecoratorThumbnailCard *card : self->m_cards) {
                    if (card && card->decoratorId() == self->m_currentDecoratorId) {
                        self->m_scrollArea->ensureWidgetVisible(card, 4, 0);
                        break;
                    }
                }
            }
        }
        self->loadVisibleThumbnails();
        self->scheduleDeferredThumbnails();
    });
}

void DecoratorPickerDialog::hideEvent(QHideEvent *event) {
    removeOutsideDismissTracking();
    QWidget::hideEvent(event);
}

void DecoratorPickerDialog::closeEvent(QCloseEvent *event) {
    m_isClosing = true;
    removeOutsideDismissTracking();
    cancelBackgroundThumbnails();
    const bool restoreOwnerFocus = !m_dismissedExternally;
    const QPointer<StickyNote> owner = m_ownerNote;
    emit dismissed();
    if (owner) {
        owner->onDecoratorPickerClosed(this, restoreOwnerFocus);
    }
    decorators::releaseTemporaryImageHeap();
    QWidget::closeEvent(event);
}

}  // namespace washi
