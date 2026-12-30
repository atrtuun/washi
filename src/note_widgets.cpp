#include "note_widgets.h"

#include "decorator_manager.h"
#include "focus_ring.h"
#include "qt_compat.h"
#include "theme.h"
#include "utils.h"

#include <QAbstractScrollArea>
#include <QApplication>
#include <QColor>
#include <QEnterEvent>
#include <QEvent>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QIconEngine>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QPen>
#include <QPixmap>
#include <QPointF>
#include <QRectF>
#include <QSizePolicy>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace washi::note_widgets {

namespace {

class PaddedIconEngine final : public QIconEngine {
public:
    PaddedIconEngine(QIcon inner, int iconSize, int gap)
        : m_inner(std::move(inner)),
          m_iconSize(std::max(1, iconSize)),
          m_gap(std::max(0, gap)) {}

    void paint(
        QPainter *painter,
        const QRect &rect,
        QIcon::Mode mode,
        QIcon::State state) override {
        if (!painter || rect.isEmpty() || m_inner.isNull()) {
            return;
        }
        const int side = std::max(1, std::min(m_iconSize, std::min(rect.width(), rect.height())));
        const int y = rect.y() + (rect.height() - side) / 2;
        m_inner.paint(painter, QRect(rect.x(), y, side, side), Qt::AlignCenter, mode, state);
    }

    QSize actualSize(const QSize &size, QIcon::Mode mode, QIcon::State state) override {
        Q_UNUSED(mode);
        Q_UNUSED(state);
        return (size.isValid() && !size.isEmpty())
                   ? size
                   : QSize(m_iconSize + m_gap, m_iconSize);
    }

    QList<QSize> availableSizes(QIcon::Mode mode, QIcon::State state) override {
        Q_UNUSED(mode);
        Q_UNUSED(state);
        return {QSize(m_iconSize + m_gap, m_iconSize)};
    }

    bool isNull() override { return m_inner.isNull(); }

    QIconEngine *clone() const override { return new PaddedIconEngine(*this); }

    QPixmap pixmap(const QSize &size, QIcon::Mode mode, QIcon::State state) override {
        const QSize req = (size.isValid() && !size.isEmpty())
                              ? size
                              : QSize(m_iconSize + m_gap, m_iconSize);
        const int totalW = std::max(1, req.width());
        const int totalH = std::max(1, req.height());
        const int innerLogical = std::max(1, std::min(m_iconSize, totalH));
        const QPixmap src = m_inner.pixmap(QSize(innerLogical, innerLogical), 1.0, mode, state);
        QPixmap padded(totalW, totalH);
        padded.fill(Qt::transparent);
        if (!src.isNull()) {
            QPainter painter(&padded);
            painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
            const double yOffset = (totalH - src.deviceIndependentSize().height()) * 0.5;
            painter.drawPixmap(QPointF(0.0, yOffset), src);
        }
        return padded;
    }

    QPixmap scaledPixmap(
        const QSize &size,
        QIcon::Mode mode,
        QIcon::State state,
        qreal scale) override {
        const double dpr = (scale > 0.0 && std::isfinite(scale))
                               ? std::clamp(static_cast<double>(scale), 1.0, 4.0)
                               : 1.0;
        const QSize req = (size.isValid() && !size.isEmpty())
                              ? size
                              : QSize(m_iconSize + m_gap, m_iconSize);
        const QSize physTotal = compat::iconEnginePhysicalSize(req, dpr);
        const int logicalH = std::max(1, static_cast<int>(std::llround(physTotal.height() / dpr)));
        const int innerLogical = std::max(1, std::min(m_iconSize, logicalH));
        const QPixmap src =
            m_inner.pixmap(QSize(innerLogical, innerLogical), dpr, mode, state);
        QPixmap padded(physTotal);
        padded.setDevicePixelRatio(dpr);
        padded.fill(Qt::transparent);
        if (!src.isNull()) {
            QPainter painter(&padded);
            painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
            const double logicalTotalH = static_cast<double>(physTotal.height()) / dpr;
            const double rawY = (logicalTotalH - src.deviceIndependentSize().height()) * 0.5;
            const double yOffset =
                (std::abs(logicalTotalH - src.deviceIndependentSize().height()) < 1e-3)
                    ? 0.0
                    : (std::round(rawY * dpr) / dpr);
            painter.drawPixmap(QPointF(0.0, yOffset), src);
        }
        return padded;
    }

private:
    QIcon m_inner;
    int m_iconSize = 18;
    int m_gap = 6;
};

}  // namespace

std::pair<QIcon, QSize> iconWithTextGap(const QIcon &icon, int size, int gap) {
    const int cleanSize = std::max(1, size);
    const int cleanGap = std::max(0, gap);
    return {
        QIcon(new PaddedIconEngine(icon, cleanSize, cleanGap)),
        QSize(cleanSize + cleanGap, cleanSize),
    };
}

// ---- DeleteButton ----

DeleteButton::DeleteButton(QWidget *parent)
    : QPushButton(QStringLiteral("Delete note"), parent) {
    setObjectName(QStringLiteral("deleteNoteBtn"));
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::NoFocus);

    constexpr int iconPx = theme::kMenuIconPx;
    const auto [idleIcon, iconSize] = iconWithTextGap(
        utils::createTrashIcon(
            QString::fromLatin1(theme::kMenuTextColor),
            iconPx,
            QString::fromLatin1(theme::kMenuDangerTextColor)),
        iconPx);
    m_idleIcon = idleIcon;
    m_armedIcon = iconWithTextGap(
                      utils::createCheckIcon(
                          QString::fromLatin1(theme::kMenuTextColor), iconPx),
                      iconPx)
                      .first;
    setIconSize(iconSize);

    m_disarmTimer = new QTimer(this);
    m_disarmTimer->setSingleShot(true);
    m_disarmTimer->setInterval(config::kDeleteConfirmWindowMs);
    connect(m_disarmTimer, &QTimer::timeout, this, &DeleteButton::disarm);
    connect(this, &QPushButton::clicked, this, &DeleteButton::onClicked);
    applyIdleStyle();
}

void DeleteButton::onClicked() {
    if (m_armed) {
        m_disarmTimer->stop();
        emit confirmed();
    } else {
        arm();
    }
}

void DeleteButton::arm() {
    m_armed = true;
    setText(QStringLiteral("Click again to confirm"));
    applyArmedStyle();
    m_disarmTimer->start();
}

void DeleteButton::disarm() {
    m_armed = false;
    setText(QStringLiteral("Delete note"));
    applyIdleStyle();
}

void DeleteButton::applyIdleStyle() {
    setIcon(m_idleIcon);
    setStyleSheet(QStringLiteral(
                      "QPushButton {\n"
                      "    background-color: transparent;\n"
                      "    color: %1;\n"
                      "    border: none;\n"
                      "    border-radius: 0px;\n"
                      "    padding: 10px 12px;\n"
                      "    margin: 0px;\n"
                      "    font-size: 10pt;\n"
                      "    font-weight: 500;\n"
                      "    text-align: left;\n"
                      "}\n"
                      "QPushButton:hover {\n"
                      "    background-color: %2;\n"
                      "    color: %3;\n"
                      "}\n"
                      "QPushButton:pressed {\n"
                      "    background-color: %4;\n"
                      "}\n")
                      .arg(QLatin1String(theme::kMenuTextColor),
                           QLatin1String(theme::kMenuDangerHoverColor),
                           QLatin1String(theme::kMenuDangerTextColor),
                           QLatin1String(theme::kMenuDangerPressedColor)));
}

void DeleteButton::applyArmedStyle() {
    setIcon(m_armedIcon);
    setStyleSheet(QStringLiteral(
        "QPushButton {\n"
        "    background-color: #d33f2f;\n"
        "    color: #ffffff;\n"
        "    border: none;\n"
        "    border-radius: 0px;\n"
        "    padding: 10px 12px;\n"
        "    margin: 0px;\n"
        "    font-size: 10pt;\n"
        "    font-weight: 600;\n"
        "    text-align: left;\n"
        "}\n"
        "QPushButton:hover {\n"
        "    background-color: #c0341d;\n"
        "}\n"
        "QPushButton:pressed {\n"
        "    background-color: #a52a1c;\n"
        "}\n"));
}

// ---- ColorPaletteBar ----

ColorPaletteBar::ColorPaletteBar(
    const QString &currentTheme, double cornerRadius, QWidget *parent)
    : QWidget(parent), m_currentTheme(currentTheme), m_cornerRadius(cornerRadius) {
    setFixedHeight(34);
    setMouseTracking(true);
    setCursor(Qt::PointingHandCursor);
}

void ColorPaletteBar::setCurrentTheme(const QString &theme) {
    m_currentTheme = theme;
    update();
}

int ColorPaletteBar::indexAt(double x) const {
    const int n = config::themes().size();
    const double w = static_cast<double>(width());
    if (w <= 0.0 || n <= 0) {
        return 0;
    }
    const int idx = static_cast<int>(x * n / w);
    return std::max(0, std::min(n - 1, idx));
}

void ColorPaletteBar::paintEvent(QPaintEvent *event) {
    Q_UNUSED(event);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);

    const double w = static_cast<double>(width());
    const double h = static_cast<double>(height());
    const double r = m_cornerRadius;

    QPainterPath clipPath;
    clipPath.moveTo(r, 0.5);
    clipPath.lineTo(w - r - 0.5, 0.5);
    clipPath.arcTo(w - 2.0 * r - 0.5, 0.5, 2.0 * r, 2.0 * r, 90.0, -90.0);
    clipPath.lineTo(w - 0.5, h);
    clipPath.lineTo(0.5, h);
    clipPath.lineTo(0.5, r);
    clipPath.arcTo(0.5, 0.5, 2.0 * r, 2.0 * r, 180.0, -90.0);
    clipPath.closeSubpath();

    p.save();
    p.setClipPath(clipPath);

    const auto &swatches = config::themes();
    const int n = swatches.size();
    for (int i = 0; i < n; ++i) {
        const auto &sw = swatches.at(i);
        const double x1 = std::round(i * w / n);
        const double x2 = std::round((i + 1) * w / n);
        const QRectF blockRect(x1, 0.0, x2 - x1, h);

        p.fillRect(blockRect, QColor(sw.bg));
        if (i == m_hoveredIdx) {
            p.fillRect(blockRect, QColor(255, 255, 255, 50));
        }
        if (sw.id == m_currentTheme) {
            const QString tickColor = utils::isDarkColor(sw.bg)
                                          ? QStringLiteral("#ffffff")
                                          : QStringLiteral("#1a1a1a");
            const QPixmap tick = utils::iconPixmap(
                QStringLiteral("check"), tickColor, 16, 0.0, devicePixelRatioF());
            const double cx = (x1 + x2) / 2.0;
            const double cy = h / 2.0;
            p.drawPixmap(
                static_cast<int>(std::llround(cx - 8.0)),
                static_cast<int>(std::llround(cy - 8.0)),
                tick);
        }
    }
    p.restore();

    p.setPen(QPen(QColor(QLatin1String(theme::kMenuDividerColor)), 1));
    p.drawLine(QPointF(0.0, h - 0.5), QPointF(w, h - 0.5));
}

void ColorPaletteBar::mouseMoveEvent(QMouseEvent *event) {
    const int idx = indexAt(event->position().x());
    if (idx != m_hoveredIdx) {
        m_hoveredIdx = idx;
        QString cap = config::themes().at(idx).id;
        if (!cap.isEmpty()) {
            cap[0] = cap[0].toUpper();
        }
        setToolTip(QStringLiteral("%1 theme").arg(cap));
        update();
    }
    QWidget::mouseMoveEvent(event);
}

void ColorPaletteBar::leaveEvent(QEvent *event) {
    m_hoveredIdx = -1;
    update();
    QWidget::leaveEvent(event);
}

void ColorPaletteBar::mousePressEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton) {
        const int idx = indexAt(event->position().x());
        const QString name = config::themes().at(idx).id;
        m_currentTheme = name;
        update();
        emit themeSelected(name);
    }
    QWidget::mousePressEvent(event);
}

// ---- OptionsToggleButton ----

OptionsToggleButton::OptionsToggleButton(
    const QString &label,
    const QIcon &icon,
    int iconPx,
    bool checked,
    QWidget *parent)
    : QPushButton(label, parent) {
    setObjectName(QStringLiteral("keepOnDesktopBtn"));
    setCheckable(true);
    setChecked(checked);
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::NoFocus);
    const auto [paddedIcon, iconSize] = iconWithTextGap(icon, iconPx);
    setIcon(paddedIcon);
    setIconSize(iconSize);
    setStyleSheet(QStringLiteral(
                      "QPushButton#keepOnDesktopBtn {\n"
                      "    background-color: transparent;\n"
                      "    color: %1;\n"
                      "    border: none;\n"
                      "    border-radius: 0px;\n"
                      "    padding: 10px 36px 10px 12px;\n"
                      "    margin: 0px;\n"
                      "    font-size: 10pt;\n"
                      "    font-weight: 500;\n"
                      "    text-align: left;\n"
                      "}\n"
                      "QPushButton#keepOnDesktopBtn:hover {\n"
                      "    background-color: %2;\n"
                      "}\n"
                      "QPushButton#keepOnDesktopBtn:pressed {\n"
                      "    background-color: %3;\n"
                      "}\n")
                      .arg(QLatin1String(theme::kMenuTextColor),
                           QLatin1String(theme::kMenuHoverColor),
                           QLatin1String(theme::kMenuPressedColor)));
}

void OptionsToggleButton::paintEvent(QPaintEvent *event) {
    QPushButton::paintEvent(event);
    if (!isChecked()) {
        return;
    }
    constexpr int checkPx = 16;
    constexpr int rightPad = 12;
    QPainter painter(this);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    const QPixmap checkPm = utils::iconPixmap(
        QStringLiteral("check"),
        QString::fromLatin1(theme::kFocusRingColor),
        checkPx,
        0.0,
        devicePixelRatioF());
    const int cx = width() - rightPad - checkPx;
    const int cy = (height() - checkPx) / 2;
    painter.drawPixmap(cx, cy, checkPm);
}

// ---- OptionsPanel ----

OptionsPanel::OptionsPanel(
    const QString &currentTheme,
    const QString &isDecorated,
    QWidget *parent,
    bool keepOnDesktop,
    bool showKeepOnDesktop)
    : QWidget(parent, Qt::Popup | Qt::FramelessWindowHint),
      m_currentTheme(currentTheme),
      m_decoratorType(decorators::normalizeDecoratorId(isDecorated)),
      m_keepOnDesktop(keepOnDesktop),
      m_showKeepOnDesktop(showKeepOnDesktop) {
    setObjectName(QStringLiteral("optionsPanel"));
    setAttribute(Qt::WA_StyledBackground, true);
    setAttribute(Qt::WA_TranslucentBackground, true);
    setupUi();
}

void OptionsPanel::paintEvent(QPaintEvent *event) {
    Q_UNUSED(event);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(QLatin1String(theme::kMenuBgColor)));
    p.drawRoundedRect(QRectF(rect()), config::kCornerRadiusPx, config::kCornerRadiusPx);
}

void OptionsPanel::hideEvent(QHideEvent *event) {
    QWidget::hideEvent(event);
    if (!m_dismissed) {
        m_dismissed = true;
        emit dismissed(this);
        deleteLater();
    }
}

void OptionsPanel::setupUi() {
    auto *mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(0, 0, 0, 0);
    mainLayout->setSpacing(0);

    m_paletteBar = new ColorPaletteBar(m_currentTheme, config::kCornerRadiusPx, this);
    connect(m_paletteBar, &ColorPaletteBar::themeSelected, this, &OptionsPanel::themeSelected);
    mainLayout->addWidget(m_paletteBar);

    constexpr int iconPx = theme::kMenuIconPx;

    m_notesListBtn = new QPushButton(QStringLiteral("Notes list"), this);
    const auto [notesIcon, notesIconSz] = iconWithTextGap(
        utils::createNotesListIcon(QString::fromLatin1(theme::kMenuTextColor), iconPx),
        iconPx);
    m_notesListBtn->setIcon(notesIcon);
    m_notesListBtn->setIconSize(notesIconSz);
    m_notesListBtn->setCursor(Qt::PointingHandCursor);
    m_notesListBtn->setFocusPolicy(Qt::NoFocus);
    m_notesListBtn->setToolTip(QStringLiteral("Open notes list"));
    m_notesListBtn->setStyleSheet(QStringLiteral(
                                      "QPushButton {\n"
                                      "    background-color: transparent;\n"
                                      "    color: %1;\n"
                                      "    border: none;\n"
                                      "    border-radius: 0px;\n"
                                      "    padding: 10px 12px;\n"
                                      "    margin: 0px;\n"
                                      "    font-size: 10pt;\n"
                                      "    font-weight: 500;\n"
                                      "    text-align: left;\n"
                                      "}\n"
                                      "QPushButton:hover {\n"
                                      "    background-color: %2;\n"
                                      "}\n"
                                      "QPushButton:pressed {\n"
                                      "    background-color: %3;\n"
                                      "}\n")
                                      .arg(QLatin1String(theme::kMenuTextColor),
                                           QLatin1String(theme::kMenuHoverColor),
                                           QLatin1String(theme::kMenuPressedColor)));
    connect(m_notesListBtn, &QPushButton::clicked, this, [this]() {
        emit notesListRequested();
        close();
    });
    mainLayout->addWidget(m_notesListBtn);

    m_deleteBtn = new DeleteButton(this);
    connect(m_deleteBtn, &DeleteButton::confirmed, this, &OptionsPanel::deleteRequested);
    mainLayout->addWidget(m_deleteBtn);

    m_keepOnDesktopBtn = new OptionsToggleButton(
        QStringLiteral("Keep on desktop"),
        utils::createControlIcon(
            QStringLiteral("device-desktop"),
            QString::fromLatin1(theme::kMenuTextColor),
            iconPx),
        iconPx,
        m_keepOnDesktop,
        this);
    m_keepOnDesktopBtn->setToolTip(QStringLiteral(
        "Keep this note open on the desktop instead of collapsing when switching windows"));
    connect(
        m_keepOnDesktopBtn,
        &OptionsToggleButton::toggled,
        this,
        &OptionsPanel::keepOnDesktopToggled);
    m_keepOnDesktopBtn->setVisible(m_showKeepOnDesktop);
    mainLayout->addWidget(m_keepOnDesktopBtn);

    m_decoratorBtn = new QPushButton(this);
    m_decoratorBtn->setCursor(Qt::PointingHandCursor);
    m_decoratorBtn->setFocusPolicy(Qt::NoFocus);
    m_decoratorBtn->setToolTip(QStringLiteral("Toggle cute decoration sticker on this note"));
    m_decoratorBtn->setStyleSheet(QStringLiteral(
                                      "QPushButton {\n"
                                      "    background-color: transparent;\n"
                                      "    color: %1;\n"
                                      "    border: none;\n"
                                      "    border-radius: 0px;\n"
                                      "    border-bottom-left-radius: %4px;\n"
                                      "    border-bottom-right-radius: %4px;\n"
                                      "    padding: 10px 12px;\n"
                                      "    margin: 0px;\n"
                                      "    font-size: 10pt;\n"
                                      "    font-weight: 500;\n"
                                      "    text-align: left;\n"
                                      "}\n"
                                      "QPushButton:hover {\n"
                                      "    background-color: %2;\n"
                                      "}\n"
                                      "QPushButton:pressed {\n"
                                      "    background-color: %3;\n"
                                      "}\n")
                                      .arg(QLatin1String(theme::kMenuTextColor),
                                           QLatin1String(theme::kMenuHoverColor),
                                           QLatin1String(theme::kMenuPressedColor))
                                      .arg(config::kCornerRadiusPx));
    refreshDecoratorBtn();
    connect(
        m_decoratorBtn,
        &QPushButton::clicked,
        this,
        &OptionsPanel::decoratorPickerRequested);
    mainLayout->addWidget(m_decoratorBtn);

    setFixedWidth(230);
}

void OptionsPanel::setDecoratorType(const QString &decoratorType) {
    m_decoratorType = decoratorType;
    refreshDecoratorBtn();
}

void OptionsPanel::refreshDecoratorBtn() {
    QString text;
    if (m_decoratorType == QLatin1String("vases")) {
        text = QStringLiteral("Decorate: Vases");
    } else if (m_decoratorType == QLatin1String("autumn")) {
        text = QStringLiteral("Decorate: Autumn");
    } else if (m_decoratorType == QLatin1String("lamp")) {
        text = QStringLiteral("Decorate: Street Lamp");
    } else if (m_decoratorType == QLatin1String("none")) {
        text = QStringLiteral("Decorate: Off");
    } else if (m_decoratorType.startsWith(QLatin1String("custom:"))) {
        text = QStringLiteral("Decorate: Custom");
    } else {
        text = QStringLiteral("Decorate...");
    }
    m_decoratorBtn->setText(text);

    constexpr int iconPx = theme::kMenuIconPx;
    const QIcon rawIcon =
        (m_decoratorType == QLatin1String("none"))
            ? utils::createControlIcon(
                  QStringLiteral("photo-off"),
                  QString::fromLatin1(theme::kMenuTextColor),
                  iconPx)
            : utils::createImageIcon(QString::fromLatin1(theme::kMenuTextColor), iconPx);
    const auto [icon, iconSz] = iconWithTextGap(rawIcon, iconPx);
    m_decoratorBtn->setIcon(icon);
    m_decoratorBtn->setIconSize(iconSz);
}

QString OptionsPanel::cycleDecorator() {
    static const QStringList cycle = {
        QStringLiteral("vases"),
        QStringLiteral("autumn"),
        QStringLiteral("lamp"),
        QStringLiteral("none"),
    };
    int idx = cycle.indexOf(m_decoratorType);
    if (idx < 0) {
        idx = 0;
    }
    const QString nextType = cycle.at((idx + 1) % cycle.size());
    m_decoratorType = nextType;
    refreshDecoratorBtn();
    emit decoratorChanged(nextType);
    emit decoratorToggled(nextType != QLatin1String("none"));
    return nextType;
}

// ---- EditableTitleLabel ----

EditableTitleLabel::EditableTitleLabel(QWidget *parent, bool subtle, bool lazyEdit)
    : QWidget(parent), m_isSubtle(subtle) {
    setObjectName(QStringLiteral("titlePill"));
    setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);

    m_stack = new QStackedLayout(this);
    m_stack->setContentsMargins(8, 2, 8, 2);

    m_label = new QLabel(QString(), this);
    m_label->setObjectName(QStringLiteral("titleLabel"));
    m_label->setAlignment(Qt::AlignVCenter | Qt::AlignLeft);
    m_label->setCursor(Qt::ArrowCursor);
    m_label->installEventFilter(this);
    m_stack->addWidget(m_label);

    if (!lazyEdit) {
        ensureEdit();
    }
    m_stack->setCurrentIndex(0);
    updateDisplay();
}

QLineEdit *EditableTitleLabel::ensureEdit() {
    if (m_editWidget) {
        return m_editWidget;
    }
    auto *edit = new QLineEdit(QString(), this);
    edit->setMaxLength(config::kMaxTitleLength);
    edit->setFrame(false);
    edit->installEventFilter(this);
    widgets::installLineEditContextMenu(edit);
    connect(edit, &QLineEdit::editingFinished, this, &EditableTitleLabel::onEditingFinished);
    m_stack->addWidget(edit);
    m_editWidget = edit;
    if (m_pendingEditQss.has_value()) {
        m_lastEditQss = *m_pendingEditQss;
        edit->setStyleSheet(*m_pendingEditQss);
    }
    if (m_onEditCreated) {
        m_onEditCreated(edit);
    }
    return edit;
}

void EditableTitleLabel::setText(const QString &text) {
    m_currentText = text;
    updateDisplay();
    updateGeometry();
}

void EditableTitleLabel::setEditable(bool editable) {
    if (m_editable == editable) {
        return;
    }
    m_editable = editable;
    if (!editable && isEditing()) {
        onEditingFinished();
    }
    m_label->setCursor(Qt::ArrowCursor);
    updateDisplay();
    applyPillStyle();
}

bool EditableTitleLabel::isEditing() const {
    return m_editWidget != nullptr && m_stack->currentIndex() == 1;
}

bool EditableTitleLabel::startEditing() {
    if (!m_editable || m_isSubtle) {
        return false;
    }
    if (!isEditing()) {
        enterEditMode();
    }
    return true;
}

void EditableTitleLabel::commitEdit() {
    if (isEditing()) {
        onEditingFinished();
    }
}

void EditableTitleLabel::setSubtle(bool subtle) {
    if (m_isSubtle == subtle) {
        return;
    }
    m_isSubtle = subtle;
    m_label->setCursor(Qt::ArrowCursor);
    updateDisplay();
    refreshTextQss();
}

void EditableTitleLabel::applyTextStyle(
    const QString &textColor, const QString &hoverOverlay, bool isDarkTheme) {
    m_textColor = textColor;
    m_hoverOverlay = hoverOverlay;
    m_isDarkTheme = isDarkTheme;
    refreshTextQss();
}

void EditableTitleLabel::refreshTextQss() {
    QString textQss;
    if (m_isSubtle) {
        const char *subtleColor = m_isDarkTheme ? "#888888" : "#757575";
        textQss = QStringLiteral("color: %1; background-color: transparent; font-size: 10pt; font-weight: 500;")
                      .arg(QLatin1String(subtleColor));
    } else {
        textQss = QStringLiteral("color: %1; background-color: transparent; font-size: 10pt; font-weight: 600;")
                      .arg(m_textColor);
    }

    const QString labelQss = QStringLiteral("QLabel#titleLabel { %1 }").arg(textQss);
    if (!m_lastLabelQss.has_value() || *m_lastLabelQss != labelQss) {
        m_lastLabelQss = labelQss;
        m_label->setStyleSheet(labelQss);
    }

    const QString editQss = QStringLiteral(
                                "QLineEdit { %1 border: none; padding: 0px; "
                                "selection-background-color: %2; selection-color: %3; }")
                                .arg(textQss,
                                     QLatin1String(theme::kTextHighlightColor),
                                     QLatin1String(theme::kTextHighlightedTextColor));
    m_pendingEditQss = editQss;
    if (m_editWidget && (!m_lastEditQss.has_value() || *m_lastEditQss != editQss)) {
        m_lastEditQss = editQss;
        m_editWidget->setStyleSheet(editQss);
    }
    applyPillStyle();
}

void EditableTitleLabel::applyPillStyle() {
    QString qss;
    if (!m_editable || m_isSubtle) {
        if (!m_lastPillQss.has_value()) {
            return;
        }
        qss = QStringLiteral(
            "QWidget#titlePill { background-color: transparent; border-radius: 10px; }");
    } else if (isEditing()) {
        qss = QStringLiteral(
                  "QWidget#titlePill { background-color: %1; border-radius: 10px; }")
                  .arg(m_hoverOverlay);
    } else {
        qss = QStringLiteral(
                  "QWidget#titlePill { background-color: transparent; border-radius: 10px; } "
                  "QWidget#titlePill:hover { background-color: %1; }")
                  .arg(m_hoverOverlay);
    }
    if (!m_lastPillQss.has_value() || *m_lastPillQss != qss) {
        m_lastPillQss = qss;
        setStyleSheet(qss);
    }
}

bool EditableTitleLabel::eventFilter(QObject *obj, QEvent *event) {
    const QEvent::Type t = event->type();
    if (t != QEvent::MouseButtonDblClick && t != QEvent::KeyPress) {
        return QWidget::eventFilter(obj, event);
    }
    if (obj == m_label) {
        if (t == QEvent::MouseButtonDblClick &&
            static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton) {
            if (m_editable && !m_isSubtle) {
                enterEditMode();
                return true;
            }
        }
    } else if (obj == m_editWidget && t == QEvent::KeyPress) {
        const int k = static_cast<QKeyEvent *>(event)->key();
        if (k == Qt::Key_Escape) {
            cancelEdit();
            emit focusBodyRequested();
            return true;
        }
        if (k == Qt::Key_Return || k == Qt::Key_Enter) {
            onEditingFinished();
            emit focusBodyRequested();
            return true;
        }
    }
    return QWidget::eventFilter(obj, event);
}

void EditableTitleLabel::mouseDoubleClickEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton && m_editable && !m_isSubtle && !isEditing()) {
        enterEditMode();
        event->accept();
        return;
    }
    QWidget::mouseDoubleClickEvent(event);
}

void EditableTitleLabel::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    updateDisplay();
}

void EditableTitleLabel::enterEditMode() {
    QLineEdit *edit = ensureEdit();
    edit->setText(m_currentText);
    m_stack->setCurrentIndex(1);
    applyPillStyle();
    edit->setFocus(Qt::MouseFocusReason);
    edit->selectAll();
}

void EditableTitleLabel::onEditingFinished() {
    if (!isEditing()) {
        return;
    }
    const QString newText = m_editWidget->text();
    m_stack->setCurrentIndex(0);
    updateDisplay();
    applyPillStyle();
    emit committed(newText);
}

void EditableTitleLabel::cancelEdit() {
    if (!isEditing()) {
        return;
    }
    m_editWidget->blockSignals(true);
    m_stack->setCurrentIndex(0);
    m_editWidget->blockSignals(false);
    updateDisplay();
    applyPillStyle();
}

void EditableTitleLabel::updateDisplay() {
    const QString &text = m_currentText;
    QString displayText;
    bool isElided = false;
    if (!text.isEmpty()) {
        const QFontMetrics metrics(m_label->font());
        const QMargins m = m_stack->contentsMargins();
        const int avail = width() - m.left() - m.right() - 2;
        if (avail <= 0 || metrics.horizontalAdvance(text) <= avail) {
            displayText = text;
        } else {
            displayText = metrics.elidedText(text, Qt::ElideRight, std::max(20, avail));
        }
        isElided = (displayText != text);
    }

    if (m_label->text() != displayText) {
        m_label->setText(displayText);
    }

    QString tooltip;
    if (m_editable && !m_isSubtle) {
        const QString hint =
            QStringLiteral("Double-click to rename (%1)")
                .arg(config::shortcut(QStringLiteral("rename_note")));
        tooltip = (!text.isEmpty() && isElided) ? QStringLiteral("%1\n%2").arg(text, hint) : hint;
    } else if (!text.isEmpty() && isElided) {
        tooltip = text;
    }

    if (m_label->toolTip() != tooltip) {
        m_label->setToolTip(tooltip);
    }
    if (toolTip() != tooltip) {
        setToolTip(tooltip);
    }
}

QSize EditableTitleLabel::sizeHint() const {
    const QFontMetrics metrics(m_label->font());
    const int textW = metrics.horizontalAdvance(
        m_currentText.isEmpty() ? QStringLiteral(" ") : m_currentText);
    const QMargins m = m_stack->contentsMargins();
    return QSize(textW + m.left() + m.right() + 2, metrics.height() + m.top() + m.bottom());
}

QSize EditableTitleLabel::minimumSizeHint() const {
    const QFontMetrics metrics(m_label->font());
    const QMargins m = m_stack->contentsMargins();
    return QSize(24 + m.left() + m.right(), metrics.height() + m.top() + m.bottom());
}

// ---- DragHandle ----

DragHandle::DragHandle(QWidget *parent, bool subtle, bool lazyEdit) : QWidget(parent) {
    setObjectName(QStringLiteral("dragHandle"));
    setAutoFillBackground(false);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(8, 0, 8, 0);
    layout->setSpacing(0);

    m_titleWidget = new EditableTitleLabel(this, subtle, lazyEdit);
    layout->addWidget(m_titleWidget, 0, Qt::AlignVCenter);

    m_dragArea = new QWidget(this);
    m_dragArea->setObjectName(QStringLiteral("dragArea"));
    m_dragArea->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    m_dragArea->setMinimumWidth(config::kTitleDragSpacerWidth);
    m_dragArea->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    m_dragArea->setAutoFillBackground(false);
    layout->addWidget(m_dragArea);
}

void DragHandle::mouseDoubleClickEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton) {
        emit collapseRequested();
        event->accept();
    } else {
        QWidget::mouseDoubleClickEvent(event);
    }
}

// ---- TitleBar ----

TitleBar::TitleBar(
    QWidget *parent, bool deferTheme, bool focused, bool lazyControls)
    : QWidget(parent), m_isFocused(focused) {
    setObjectName(QStringLiteral("titleBar"));
    setAttribute(Qt::WA_StyledBackground, true);
    setFixedHeight(config::kTitleBarHeight);
    setupUi(deferTheme, lazyControls);
}

void TitleBar::setupUi(bool deferTheme, bool lazyControls) {
    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(4, 0, 4, 0);
    layout->setSpacing(4);

    m_dragHandle = new DragHandle(this, !m_isFocused, lazyControls);
    connect(
        m_dragHandle->titleWidget(),
        &EditableTitleLabel::committed,
        this,
        &TitleBar::titleCommitted);
    connect(
        m_dragHandle->titleWidget(),
        &EditableTitleLabel::focusBodyRequested,
        this,
        &TitleBar::focusBodyRequested);
    connect(m_dragHandle, &DragHandle::collapseRequested, this, &TitleBar::collapseRequested);
    layout->addWidget(m_dragHandle);

    if (!lazyControls) {
        ensureControls(deferTheme);
    }
}

widgets::FloatingButton *TitleBar::addBtn() {
    ensureControls();
    return m_addBtn;
}

widgets::FloatingButton *TitleBar::pinBtn() {
    ensureControls();
    return m_pinBtn;
}

widgets::FloatingButton *TitleBar::optsBtn() {
    ensureControls();
    return m_optsBtn;
}

widgets::FloatingButton *TitleBar::closeBtn() {
    ensureControls();
    return m_closeBtn;
}

void TitleBar::ensureControls(bool deferTheme) {
    if (m_controlsBuilt) {
        return;
    }
    m_controlsBuilt = true;
    const bool defer = deferTheme || m_pendingBtnTheme.has_value();
    auto *lay = qobject_cast<QHBoxLayout *>(layout());

    m_addBtn = new widgets::FloatingButton(
        QString(),
        widgets::FloatingButton::Tone::TitleBar,
        false,
        true,
        {},
        QStringLiteral("New note"),
        config::shortcut(QStringLiteral("new_note")),
        {},
        std::nullopt,
        std::nullopt,
        defer,
        this);
    connect(m_addBtn, &QPushButton::clicked, this, &TitleBar::newNoteRequested);
    lay->insertWidget(0, m_addBtn);

    m_pinBtn = new widgets::FloatingButton(
        QString(),
        widgets::FloatingButton::Tone::TitleBar,
        true,
        false,
        {},
        QStringLiteral("Always on top"),
        {},
        {},
        std::nullopt,
        std::nullopt,
        defer,
        this);
    if (QApplication::platformName() != QLatin1String("xcb")) {
        m_pinBtn->setEnabled(false);
        m_pinBtn->setToolTip(
            QStringLiteral("Always on top needs X11 or XWayland — unavailable in this session"));
    }
    if (m_pinnedState) {
        m_pinBtn->blockSignals(true);
        m_pinBtn->setChecked(true);
        m_pinBtn->blockSignals(false);
    }
    connect(m_pinBtn, &QPushButton::toggled, this, &TitleBar::refreshPinIcon);
    connect(m_pinBtn, &QPushButton::toggled, this, &TitleBar::pinToggled);
    lay->addWidget(m_pinBtn);

    m_optsBtn = new widgets::FloatingButton(
        QString(),
        widgets::FloatingButton::Tone::TitleBar,
        false,
        true,
        {},
        QStringLiteral("Options"),
        {},
        {},
        std::nullopt,
        std::nullopt,
        defer,
        this);
    connect(m_optsBtn, &QPushButton::clicked, this, &TitleBar::optionsRequested);
    lay->addWidget(m_optsBtn);

    m_closeBtn = new widgets::FloatingButton(
        QString(),
        widgets::FloatingButton::Tone::Close,
        false,
        true,
        {},
        QStringLiteral("Close note"),
        config::shortcut(QStringLiteral("close_note")),
        {},
        std::nullopt,
        std::nullopt,
        defer,
        this);
    connect(m_closeBtn, &QPushButton::clicked, this, &TitleBar::closeRequested);
    lay->addWidget(m_closeBtn);

    if (m_autoCollapseHintEnabled) {
        setAutoCollapseHint(true);
    }
    if (m_pendingBtnTheme.has_value()) {
        applyControlsTheme(m_pendingBtnTheme->first, m_pendingBtnTheme->second);
    } else if (!deferTheme) {
        refreshPinIcon();
    }
    applyVisibility();
    if (m_onControlsBuilt) {
        m_onControlsBuilt({m_addBtn, m_pinBtn, m_optsBtn, m_closeBtn});
    }
}

void TitleBar::setPinned(bool pinned) {
    m_pinnedState = pinned;
    if (!m_controlsBuilt) {
        return;
    }
    m_pinBtn->blockSignals(true);
    m_pinBtn->setChecked(m_pinnedState);
    m_pinBtn->blockSignals(false);
    refreshPinIcon();
}

void TitleBar::setAutoCollapseHint(bool enabled) {
    m_autoCollapseHintEnabled = enabled;
    if (!m_controlsBuilt || !m_pinBtn->isEnabled()) {
        return;
    }
    if (enabled) {
        m_pinBtn->setToolTip(
            QStringLiteral("Always on top (stay open when switching windows)"));
    } else {
        m_pinBtn->setToolTip(QStringLiteral("Always on top"));
    }
}

void TitleBar::refreshPinIcon() {
    if (!m_controlsBuilt) {
        return;
    }
    const int iconPx =
        std::max(14, static_cast<int>(widgets::FloatingButton::kTitleBarSize * 0.58));
    const QString pinInactive = m_btnColor;
    const QString pinActive =
        m_isDarkTheme ? QStringLiteral("#ffffff") : QStringLiteral("#111111");
    m_pinBtn->setIcon(
        utils::createPinIcon(pinInactive, iconPx, m_pinBtn->isChecked(), pinActive));
    m_pinBtn->setIconSize(QSize(iconPx, iconPx));
}

void TitleBar::applyControlsTheme(const QString &btnColor, bool isDarkTheme) {
    m_lastControlsTheme = std::make_pair(btnColor, isDarkTheme);
    const QString pinActive =
        isDarkTheme ? QStringLiteral("#ffffff") : QStringLiteral("#111111");

    const QList<widgets::FloatingButton *> stdBtns = {m_addBtn, m_optsBtn, m_closeBtn};
    widgets::FloatingButton::applyThemeToAll(stdBtns, btnColor, isDarkTheme);
    m_pinBtn->applyTheme(btnColor, isDarkTheme, pinActive);

    const int iconPx =
        std::max(14, static_cast<int>(widgets::FloatingButton::kTitleBarSize * 0.58));
    m_addBtn->setIcon(utils::createPlusIcon(btnColor, iconPx));
    m_addBtn->setIconSize(QSize(iconPx, iconPx));
    m_optsBtn->setIcon(utils::createOptionsIcon(btnColor, iconPx));
    m_optsBtn->setIconSize(QSize(iconPx, iconPx));
    m_closeBtn->setIcon(utils::createCloseIcon(btnColor, iconPx));
    m_closeBtn->setIconSize(QSize(iconPx, iconPx));
    refreshPinIcon();
}

void TitleBar::applyColors(
    const QString &titleBg,
    const QString &btnColor,
    const QString &hoverOverlay,
    bool isDarkTheme,
    const QString &noteBg) {
    m_titleBg = titleBg;
    if (!noteBg.isEmpty()) {
        m_noteBg = noteBg;
    }
    m_btnColor = btnColor;
    m_isDarkTheme = isDarkTheme;
    rebuildBarStyle();

    const auto nextTheme = std::make_pair(btnColor, isDarkTheme);
    m_pendingBtnTheme = nextTheme;
    if (m_controlsBuilt && (!m_lastControlsTheme.has_value() || *m_lastControlsTheme != nextTheme)) {
        applyControlsTheme(btnColor, isDarkTheme);
    }

    m_dragHandle->titleWidget()->applyTextStyle(btnColor, hoverOverlay, isDarkTheme);
}

void TitleBar::setControlsVisible(bool visible) {
    if (!visible && !m_controlsBuilt) {
        return;
    }
    ensureControls();
    m_addBtn->setVisible(visible);
    m_pinBtn->setVisible(visible);
    m_optsBtn->setVisible(visible);
    m_closeBtn->setVisible(visible);
}

void TitleBar::setCompact(bool compact) {
    if (m_compact == compact) {
        return;
    }
    m_compact = compact;
    if (m_isFocused) {
        applyVisibility();
    }
}

void TitleBar::applyVisibility() {
    m_dragHandle->show();
    if (!m_isFocused) {
        if (m_controlsBuilt) {
            setControlsVisible(false);
        }
        m_dragHandle->titleWidget()->show();
        m_dragHandle->titleWidget()->setSubtle(true);
        return;
    }
    ensureControls();
    m_addBtn->setVisible(!m_compact);
    m_pinBtn->setVisible(true);
    m_optsBtn->setVisible(true);
    m_closeBtn->setVisible(true);
    m_dragHandle->titleWidget()->setVisible(true);
    m_dragHandle->titleWidget()->setSubtle(false);
}

void TitleBar::setFocused(bool focused) {
    if (m_isFocused == focused && m_lastBarQss.has_value() && (!focused || m_controlsBuilt)) {
        return;
    }
    m_isFocused = focused;
    layout()->setContentsMargins(4, 0, 4, 0);
    applyVisibility();
    setFixedHeight(config::kTitleBarHeight);
    rebuildBarStyle();
}

void TitleBar::rebuildBarStyle() {
    const int targetR = config::kCornerRadiusPx;
    const QString &currentBg = m_isFocused ? m_titleBg : m_noteBg;
    const QString qss = QStringLiteral(
                            "QWidget#titleBar {\n"
                            "    background-color: %1;\n"
                            "    border-top-left-radius: %2px;\n"
                            "    border-top-right-radius: %2px;\n"
                            "    border-bottom-left-radius: 0px;\n"
                            "    border-bottom-right-radius: 0px;\n"
                            "}\n")
                            .arg(currentBg)
                            .arg(targetR);
    if (!m_lastBarQss.has_value() || *m_lastBarQss != qss) {
        m_lastBarQss = qss;
        setStyleSheet(qss);
    }
    m_dragHandle->applyBg(currentBg);
}

void TitleBar::setTitleText(const QString &text) {
    m_dragHandle->titleWidget()->setText(text);
}

void TitleBar::setTitleEditable(bool editable) {
    m_dragHandle->titleWidget()->setEditable(editable);
}

bool TitleBar::startTitleEdit() {
    return m_dragHandle->titleWidget()->startEditing();
}

// ---- FindBar ----

FindBar::FindBar(QWidget *parent) : QWidget(parent) {
    setObjectName(QStringLiteral("findBar"));
    setAttribute(Qt::WA_StyledBackground, true);
    setFixedHeight(kBarHeight);
    setupUi();
}

void FindBar::setupUi() {
    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(8, 4, 4, 4);
    layout->setSpacing(2);

    m_input = new QLineEdit(this);
    m_input->setObjectName(QStringLiteral("findInput"));
    m_input->setPlaceholderText(QStringLiteral("Find..."));
    m_input->setAccessibleName(QStringLiteral("Find in note"));
    m_input->setFixedHeight(26);
    m_input->setMinimumWidth(0);
    m_input->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    widgets::installLineEditContextMenu(m_input);
    m_input->installEventFilter(this);
    connect(m_input, &QLineEdit::textChanged, this, &FindBar::queryChanged);
    layout->addWidget(m_input, 1);

    m_countLabel = new QLabel(QString(), this);
    m_countLabel->setObjectName(QStringLiteral("findCountLabel"));
    m_countLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_countLabel->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    m_countLabel->hide();
    layout->addWidget(m_countLabel);

    m_prevBtn = new widgets::FloatingButton(
        QString(),
        widgets::FloatingButton::Tone::TitleBar,
        false,
        true,
        {},
        QStringLiteral("Previous match"),
        QStringLiteral("Shift+Enter"),
        {},
        std::nullopt,
        std::nullopt,
        false,
        this);
    m_prevBtn->setObjectName(QStringLiteral("findPrevBtn"));
    m_prevBtn->setFixedSize(kButtonSize, kButtonSize);
    m_prevBtn->setEnabled(false);
    connect(m_prevBtn, &QPushButton::clicked, this, &FindBar::findPreviousRequested);
    layout->addWidget(m_prevBtn);

    m_nextBtn = new widgets::FloatingButton(
        QString(),
        widgets::FloatingButton::Tone::TitleBar,
        false,
        true,
        {},
        QStringLiteral("Next match"),
        QStringLiteral("Enter"),
        {},
        std::nullopt,
        std::nullopt,
        false,
        this);
    m_nextBtn->setObjectName(QStringLiteral("findNextBtn"));
    m_nextBtn->setFixedSize(kButtonSize, kButtonSize);
    m_nextBtn->setEnabled(false);
    connect(m_nextBtn, &QPushButton::clicked, this, &FindBar::findNextRequested);
    layout->addWidget(m_nextBtn);

    m_closeBtn = new widgets::FloatingButton(
        QString(),
        widgets::FloatingButton::Tone::TitleBar,
        false,
        true,
        {},
        QStringLiteral("Close find bar"),
        QStringLiteral("Esc"),
        {},
        std::nullopt,
        std::nullopt,
        false,
        this);
    m_closeBtn->setObjectName(QStringLiteral("findCloseBtn"));
    m_closeBtn->setFixedSize(kButtonSize, kButtonSize);
    connect(m_closeBtn, &QPushButton::clicked, this, &FindBar::closeRequested);
    layout->addWidget(m_closeBtn);
}

QString FindBar::query() const {
    return m_input->text();
}

void FindBar::setQuery(const QString &text) {
    m_input->setText(text);
}

void FindBar::focusInput(bool selectAll) {
    m_input->setFocus(Qt::ShortcutFocusReason);
    if (selectAll) {
        m_input->selectAll();
    }
}

void FindBar::setMatchStatus(int current, int total, bool hasQuery) {
    m_noMatches = (hasQuery && total == 0);
    const bool hasMatches = (total > 0);
    m_prevBtn->setEnabled(hasMatches);
    m_nextBtn->setEnabled(hasMatches);
    if (!hasQuery) {
        m_countLabel->setText(QString());
        m_countLabel->hide();
    } else {
        m_countLabel->setText(
            hasMatches ? QStringLiteral("%1/%2").arg(current).arg(total) : QStringLiteral("0/0"));
        m_countLabel->show();
    }
    refreshCountStyle();
}

void FindBar::refreshCountStyle() {
    QString color;
    int weight = 500;
    if (m_noMatches) {
        color = m_isDarkTheme ? QStringLiteral("#ff8a80") : QStringLiteral("#c62828");
        weight = 600;
    } else {
        color = m_btnColor;
    }
    m_countLabel->setStyleSheet(QStringLiteral(
                                    "QLabel#findCountLabel { color: %1; background-color: transparent; "
                                    "font-size: 8.5pt; font-weight: %2; padding: 0px 4px; }")
                                    .arg(color)
                                    .arg(weight));
}

void FindBar::applyColors(
    const QString &bgColor,
    const QString &textColor,
    const QString &btnColor,
    bool isDarkTheme,
    const QString &separatorColor) {
    m_bgColor = bgColor;
    m_textColor = textColor;
    m_btnColor = btnColor;
    m_isDarkTheme = isDarkTheme;
    const QString sep = separatorColor.isEmpty() ? bgColor : separatorColor;
    m_separatorColor = sep;

    const QColor cBg(bgColor);
    const QColor cSep(sep);
    const QString barBg = QColor(
                              static_cast<int>(std::llround(cBg.red() * 0.8 + cSep.red() * 0.2)),
                              static_cast<int>(std::llround(cBg.green() * 0.8 + cSep.green() * 0.2)),
                              static_cast<int>(std::llround(cBg.blue() * 0.8 + cSep.blue() * 0.2)))
                              .name();

    setStyleSheet(QStringLiteral(
                      "QWidget#findBar {\n"
                      "    background-color: %1;\n"
                      "    border-bottom: 1px solid %2;\n"
                      "}\n")
                      .arg(barBg, sep));

    QString inputBg, inputHover, inputFocusBg, inputBorder, inputText;
    if (isDarkTheme) {
        inputBg = QStringLiteral("rgba(255, 255, 255, 0.09)");
        inputHover = QStringLiteral("rgba(255, 255, 255, 0.13)");
        inputFocusBg = QStringLiteral("rgba(255, 255, 255, 0.14)");
        inputBorder = QStringLiteral("rgba(255, 255, 255, 0.14)");
        inputText = QStringLiteral("#ffffff");
    } else {
        inputBg = QStringLiteral("rgba(0, 0, 0, 0.06)");
        inputHover = QStringLiteral("rgba(0, 0, 0, 0.09)");
        inputFocusBg = QStringLiteral("rgba(255, 255, 255, 0.45)");
        inputBorder = QStringLiteral("rgba(0, 0, 0, 0.14)");
        inputText = textColor;
    }

    m_input->setStyleSheet(QStringLiteral(
                               "QLineEdit#findInput {\n"
                               "    background-color: %1;\n"
                               "    color: %2;\n"
                               "    border: 1px solid %3;\n"
                               "    border-radius: 5px;\n"
                               "    padding: 0px 6px;\n"
                               "    font-size: 9.5pt;\n"
                               "    selection-background-color: %4;\n"
                               "    selection-color: %5;\n"
                               "}\n"
                               "QLineEdit#findInput:hover {\n"
                               "    background-color: %6;\n"
                               "}\n"
                               "QLineEdit#findInput:focus {\n"
                               "    background-color: %7;\n"
                               "}\n"
                               "QLineEdit#findInput[%8=\"true\"]:focus {\n"
                               "    border: 1px solid %9;\n"
                               "}\n"
                               "QLineEdit#findInput[%8=\"true\"]:focus:hover {\n"
                               "    border-color: %10;\n"
                               "}\n")
                               .arg(inputBg,
                                    inputText,
                                    inputBorder,
                                    QLatin1String(theme::kTextHighlightColor),
                                    QLatin1String(theme::kTextHighlightedTextColor),
                                    inputHover,
                                    inputFocusBg,
                                    QLatin1String(focus_ring::kKeyboardFocusProperty),
                                    QLatin1String(theme::kFocusRingColor),
                                    QLatin1String(theme::kFocusRingHoverColor)));

    QPalette pal = m_input->palette();
    QColor placeholder(inputText);
    placeholder.setAlphaF(0.55);
    pal.setColor(QPalette::PlaceholderText, placeholder);
    m_input->setPalette(pal);

    refreshCountStyle();

    const QList<widgets::FloatingButton *> navBtns = {m_prevBtn, m_nextBtn, m_closeBtn};
    widgets::FloatingButton::applyThemeToAll(navBtns, btnColor, isDarkTheme);
    const QSize iconSz(kIconPx, kIconPx);
    m_prevBtn->setIcon(utils::createControlIcon(QStringLiteral("chevron-up"), btnColor, kIconPx));
    m_prevBtn->setIconSize(iconSz);
    m_nextBtn->setIcon(utils::createControlIcon(QStringLiteral("chevron-down"), btnColor, kIconPx));
    m_nextBtn->setIconSize(iconSz);
    m_closeBtn->setIcon(utils::createCloseIcon(btnColor, kIconPx));
    m_closeBtn->setIconSize(iconSz);
}

bool FindBar::eventFilter(QObject *obj, QEvent *event) {
    if (obj == m_input && event->type() == QEvent::KeyPress) {
        const auto *ke = static_cast<const QKeyEvent *>(event);
        const int key = ke->key();
        const Qt::KeyboardModifiers mods = ke->modifiers() & ~Qt::KeypadModifier;
        if (key == Qt::Key_Escape) {
            emit closeRequested();
            return true;
        }
        if (key == Qt::Key_Return || key == Qt::Key_Enter) {
            if (mods == Qt::ShiftModifier) {
                emit findPreviousRequested();
            } else if (mods == Qt::NoModifier) {
                emit findNextRequested();
            }
            return true;
        }
        if (key == Qt::Key_F3) {
            if (mods == Qt::ShiftModifier) {
                emit findPreviousRequested();
            } else if (mods == Qt::NoModifier) {
                emit findNextRequested();
            }
            return true;
        }
    }
    return QWidget::eventFilter(obj, event);
}

void FindBar::keyPressEvent(QKeyEvent *event) {
    if (event->key() == Qt::Key_Escape) {
        emit closeRequested();
        event->accept();
        return;
    }
    QWidget::keyPressEvent(event);
}

// ---- FormatBar ----

FormatBar::FormatBar(QWidget *parent, bool deferTheme, bool lazyUi) : QWidget(parent) {
    setObjectName(QStringLiteral("formatBar"));
    setAttribute(Qt::WA_StyledBackground, true);
    if (!lazyUi) {
        ensureButtons(deferTheme);
    }
    setFixedHeight(kDefaultBarHeight);
    resize(kDefaultBarWidth, kDefaultBarHeight);
    if (layout()) {
        layout()->setGeometry(QRect(0, 0, kDefaultBarWidth, kDefaultBarHeight));
    }
}

widgets::FloatingButton *FormatBar::boldBtn() { ensureButtons(); return m_boldBtn; }
widgets::FloatingButton *FormatBar::italicBtn() { ensureButtons(); return m_italicBtn; }
widgets::FloatingButton *FormatBar::underlineBtn() { ensureButtons(); return m_underlineBtn; }
widgets::FloatingButton *FormatBar::strikeBtn() { ensureButtons(); return m_strikeBtn; }
widgets::FloatingButton *FormatBar::bulletBtn() { ensureButtons(); return m_bulletBtn; }
widgets::FloatingButton *FormatBar::numberedBtn() { ensureButtons(); return m_numberedBtn; }
widgets::FloatingButton *FormatBar::checklistBtn() { ensureButtons(); return m_checklistBtn; }

QSize FormatBar::sizeHint() const {
    if (!m_buttonsBuilt) {
        return QSize(kDefaultBarWidth, kDefaultBarHeight);
    }
    return QWidget::sizeHint();
}

void FormatBar::showEvent(QShowEvent *event) {
    ensureButtons();
    QWidget::showEvent(event);
}

void FormatBar::setVisible(bool visible) {
    if (visible && !m_buttonsBuilt) {
        ensureButtons();
    }
    QWidget::setVisible(visible);
}

void FormatBar::ensureButtons(bool deferTheme) {
    if (m_buttonsBuilt) {
        return;
    }
    m_buttonsBuilt = true;
    const bool defer = deferTheme || m_pendingColors.has_value();
    setupUi(defer);
    if (m_pendingBtnW.has_value()) {
        for (auto *btn : buttons()) {
            btn->setFixedSize(*m_pendingBtnW, kDefaultBarHeight);
        }
    }
    if (m_pendingColors.has_value()) {
        applyColorsNow(*m_pendingColors);
    }
    if (layout()) {
        const int w = std::max(width(), kDefaultBarWidth);
        layout()->setGeometry(QRect(0, 0, w, kDefaultBarHeight));
    }
    if (m_onButtonsBuilt) {
        m_onButtonsBuilt(buttons());
    }
}

void FormatBar::setupUi(bool deferTheme) {
    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(kDefaultLeftMargin, 0, 0, 0);
    layout->setSpacing(kDefaultGap);

    m_boldBtn = makeBtn({}, QStringLiteral("boldBtn"), {}, QStringLiteral("Bold"),
                        QStringLiteral("bold"), {}, deferTheme);
    m_italicBtn = makeBtn({}, QStringLiteral("italicBtn"), {}, QStringLiteral("Italic"),
                          QStringLiteral("italic"), {}, deferTheme);
    m_underlineBtn = makeBtn({}, QStringLiteral("underlineBtn"), {}, QStringLiteral("Underline"),
                             QStringLiteral("underline"), {}, deferTheme);
    m_strikeBtn = makeBtn({}, QStringLiteral("strikeBtn"), {}, QStringLiteral("Strikethrough"),
                          QStringLiteral("strike"), {}, deferTheme);
    m_bulletBtn = makeBtn({}, QStringLiteral("bulletBtn"), {}, QStringLiteral("Bullet list"),
                          QStringLiteral("bullet"), QStringLiteral("Tab to indent"), deferTheme);
    m_numberedBtn = makeBtn({}, QStringLiteral("numberedBtn"), {}, QStringLiteral("Numbered list"),
                            QStringLiteral("numbered"), QStringLiteral("Tab to indent"), deferTheme);
    m_checklistBtn = makeBtn({}, QStringLiteral("checklistBtn"), {}, QStringLiteral("Checklist"),
                             QStringLiteral("checklist"),
                             QStringLiteral("Ctrl+Enter or click a box to tick it"), deferTheme);

    for (auto *btn : buttons()) {
        layout->addWidget(btn);
    }
    layout->addStretch(1);

    connect(m_boldBtn, &QPushButton::clicked, this, &FormatBar::boldClicked);
    connect(m_italicBtn, &QPushButton::clicked, this, &FormatBar::italicClicked);
    connect(m_underlineBtn, &QPushButton::clicked, this, &FormatBar::underlineClicked);
    connect(m_strikeBtn, &QPushButton::clicked, this, &FormatBar::strikeClicked);
    connect(m_bulletBtn, &QPushButton::clicked, this, &FormatBar::bulletClicked);
    connect(m_numberedBtn, &QPushButton::clicked, this, &FormatBar::numberedClicked);
    connect(m_checklistBtn, &QPushButton::clicked, this, &FormatBar::checklistClicked);
}

QList<widgets::FloatingButton *> FormatBar::buttons() const {
    return {m_boldBtn, m_italicBtn, m_underlineBtn, m_strikeBtn,
            m_bulletBtn, m_numberedBtn, m_checklistBtn};
}

widgets::FloatingButton *FormatBar::makeBtn(
    const QString &label,
    const QString &name,
    const QString &extraCss,
    const QString &tooltip,
    const QString &shortcutKey,
    const QString &hint,
    bool deferStyle) {
    auto *btn = new widgets::FloatingButton(
        label,
        widgets::FloatingButton::Tone::Toolbar,
        true,
        true,
        extraCss,
        tooltip,
        config::shortcut(shortcutKey),
        hint,
        QSize(kDefaultBtnWidth, kDefaultBarHeight),
        kMinBtnWidth,
        deferStyle);
    btn->setObjectName(name);
    btn->setFixedHeight(kDefaultBarHeight);
    btn->setMinimumWidth(kMinBtnWidth);
    btn->setMaximumWidth(kDefaultBtnWidth);
    btn->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    return btn;
}

void FormatBar::applySize(int widthOrSize) {
    if (widthOrSize <= 60) {
        m_btnW = widthOrSize;
        m_pendingBtnW = widthOrSize;
        if (m_buttonsBuilt) {
            for (auto *btn : buttons()) {
                btn->setFixedSize(widthOrSize, kDefaultBarHeight);
            }
        }
    }
}

void FormatBar::applyColors(
    const QString &bgColor,
    const QString &btnColor,
    bool isDarkTheme,
    const QString &separatorColor,
    const QString &activeColor,
    const QString &topBarColor) {
    const QString active = !activeColor.isEmpty()
                               ? activeColor
                               : (!topBarColor.isEmpty()
                                      ? topBarColor
                                      : (!separatorColor.isEmpty() ? separatorColor : btnColor));
    const QString sep = separatorColor.isEmpty() ? bgColor : separatorColor;
    const ColorTuple colors{bgColor, btnColor, isDarkTheme, sep, active};
    m_pendingColors = colors;
    if (!m_buttonsBuilt) {
        return;
    }
    applyColorsNow(colors);
}

void FormatBar::applyColorsNow(const ColorTuple &colors) {
    if (m_lastAppliedColors.has_value() && *m_lastAppliedColors == colors) {
        return;
    }
    m_lastAppliedColors = colors;

    const int r = config::kCornerRadiusPx;
    setStyleSheet(QStringLiteral(
                      "QWidget#formatBar {\n"
                      "    background-color: transparent;\n"
                      "    border-top: 1px solid %1;\n"
                      "    border-bottom-left-radius: %2px;\n"
                      "    border-bottom-right-radius: %2px;\n"
                      "}\n")
                      .arg(colors.sep)
                      .arg(r));
    widgets::FloatingButton::applyThemeToAll(
        buttons(), colors.btnColor, colors.isDarkTheme, colors.active);

    const QSize iconSz(kIconPx, kIconPx);
    m_boldBtn->setIcon(utils::createBoldIcon(colors.btnColor, kIconPx, colors.active));
    m_boldBtn->setIconSize(iconSz);
    m_italicBtn->setIcon(utils::createItalicIcon(colors.btnColor, kIconPx, colors.active));
    m_italicBtn->setIconSize(iconSz);
    m_underlineBtn->setIcon(
        utils::createUnderlineIcon(colors.btnColor, kIconPx, colors.active));
    m_underlineBtn->setIconSize(iconSz);
    m_strikeBtn->setIcon(utils::createStrikeIcon(colors.btnColor, kIconPx, colors.active));
    m_strikeBtn->setIconSize(iconSz);
    m_bulletBtn->setIcon(
        utils::createBulletListIcon(colors.btnColor, kIconPx, colors.active));
    m_bulletBtn->setIconSize(iconSz);
    m_numberedBtn->setIcon(
        utils::createNumberedListIcon(colors.btnColor, kIconPx, colors.active));
    m_numberedBtn->setIconSize(iconSz);
    m_checklistBtn->setIcon(
        utils::createChecklistIcon(colors.btnColor, kIconPx, colors.active));
    m_checklistBtn->setIconSize(iconSz);
}

// ---- OverlayScrollBar ----

OverlayScrollBar::OverlayScrollBar(
    QWidget *target, QWidget *parent, bool deferTheme)
    : QScrollBar(Qt::Vertical, parent ? parent : target), m_target(target) {
    setObjectName(QStringLiteral("noteScrollOverlay"));
    auto *scrollArea = qobject_cast<QAbstractScrollArea *>(target);
    m_source = scrollArea ? scrollArea->verticalScrollBar() : nullptr;

    setFocusPolicy(Qt::NoFocus);
    if (m_source) {
        setSingleStep(m_source->singleStep());
        setPageStep(m_source->pageStep());
        setRange(m_source->minimum(), m_source->maximum());
        setValue(m_source->value());
    }

    m_hideTimer = new QTimer(this);
    m_hideTimer->setSingleShot(true);
    m_hideTimer->setInterval(config::kNoteScrollbarHideDelayMs);
    connect(m_hideTimer, &QTimer::timeout, this, &OverlayScrollBar::hideIfIdle);

    if (m_source) {
        connect(m_source, &QScrollBar::valueChanged, this, &OverlayScrollBar::onSourceValue);
        connect(m_source, &QScrollBar::rangeChanged, this, &OverlayScrollBar::onSourceRange);
    }
    connect(this, &QScrollBar::valueChanged, this, &OverlayScrollBar::onOverlayValue);
    connect(this, &QScrollBar::sliderPressed, m_hideTimer, &QTimer::stop);
    connect(this, &QScrollBar::sliderReleased, this, &OverlayScrollBar::restartHideTimer);
    if (m_target) {
        m_target->installEventFilter(this);
    }

    if (!deferTheme) {
        applyStyle();
    }
    reposition();
    hide();
}

void OverlayScrollBar::applyColors(
    const QString &thumb, const QString &hover, const QString &pressed) {
    m_thumb = thumb;
    m_thumbHover = hover;
    m_thumbPressed = pressed;
    applyStyle();
}

void OverlayScrollBar::applyStyle() {
    const int w = config::kNoteScrollbarWidthPx;
    const StyleKey key{m_thumb, m_thumbHover, m_thumbPressed, w};
    if (m_lastStyleKey.has_value() && *m_lastStyleKey == key) {
        return;
    }
    m_lastStyleKey = key;
    const double radius = w / 2.0;
    setStyleSheet(QStringLiteral(
                      "QScrollBar#noteScrollOverlay:vertical {\n"
                      "    background: transparent;\n"
                      "    width: %1px;\n"
                      "    margin: 0px;\n"
                      "    border: none;\n"
                      "}\n"
                      "QScrollBar#noteScrollOverlay::handle:vertical {\n"
                      "    background: %2;\n"
                      "    border-radius: %3px;\n"
                      "    min-height: 28px;\n"
                      "}\n"
                      "QScrollBar#noteScrollOverlay::handle:vertical:hover {\n"
                      "    background: %4;\n"
                      "}\n"
                      "QScrollBar#noteScrollOverlay::handle:vertical:pressed {\n"
                      "    background: %5;\n"
                      "}\n"
                      "QScrollBar#noteScrollOverlay::add-line:vertical,\n"
                      "QScrollBar#noteScrollOverlay::sub-line:vertical {\n"
                      "    height: 0px;\n"
                      "    border: none;\n"
                      "    background: none;\n"
                      "}\n"
                      "QScrollBar#noteScrollOverlay::add-page:vertical,\n"
                      "QScrollBar#noteScrollOverlay::sub-page:vertical {\n"
                      "    background: none;\n"
                      "}\n")
                      .arg(w)
                      .arg(m_thumb)
                      .arg(radius)
                      .arg(m_thumbHover, m_thumbPressed));
}

void OverlayScrollBar::reposition() {
    if (!m_target) {
        return;
    }
    const int w = config::kNoteScrollbarWidthPx;
    const int gap = config::kNoteScrollbarEdgeGapPx;
    const int inset = config::kNoteScrollbarVerticalInsetPx;
    const int x = std::max(0, m_target->width() - gap - w);
    const int h = std::max(0, m_target->height() - (2 * inset));
    setGeometry(x, inset, w, h);
}

bool OverlayScrollBar::eventFilter(QObject *obj, QEvent *event) {
    if (obj == m_target && event->type() == QEvent::Resize) {
        reposition();
    }
    return QScrollBar::eventFilter(obj, event);
}

bool OverlayScrollBar::hasRange() const {
    return maximum() > minimum();
}

void OverlayScrollBar::reveal() {
    if (!hasRange()) {
        return;
    }
    reposition();
    show();
    raise();
    m_hideTimer->start();
}

void OverlayScrollBar::restartHideTimer() {
    if (isVisible()) {
        m_hideTimer->start();
    }
}

void OverlayScrollBar::hideIfIdle() {
    if (isSliderDown() || underMouse()) {
        m_hideTimer->start();
        return;
    }
    hide();
}

void OverlayScrollBar::enterEvent(QEnterEvent *event) {
    m_hideTimer->stop();
    QScrollBar::enterEvent(event);
}

void OverlayScrollBar::leaveEvent(QEvent *event) {
    restartHideTimer();
    QScrollBar::leaveEvent(event);
}

void OverlayScrollBar::onSourceValue(int value) {
    blockSignals(true);
    setValue(value);
    blockSignals(false);
    reveal();
}

void OverlayScrollBar::onSourceRange(int minimum, int maximum) {
    const bool wasScrollable = hasRange();
    blockSignals(true);
    setRange(minimum, maximum);
    blockSignals(false);
    if (m_source) {
        setPageStep(m_source->pageStep());
        setSingleStep(m_source->singleStep());
    }
    if (!hasRange()) {
        m_hideTimer->stop();
        hide();
    } else if (!wasScrollable) {
        reveal();
    }
}

void OverlayScrollBar::onOverlayValue(int value) {
    if (m_source && m_source->value() != value) {
        m_source->setValue(value);
    }
}

}  // namespace washi::note_widgets
