#include "collapsed_circle.h"

#include "focus_ring.h"
#include "motion.h"
#include "note_window.h"
#include "qt_compat.h"
#include "shadow.h"
#include "theme.h"
#include "utils.h"
#include "widgets.h"
#include "xwm.h"

#include <QAction>
#include <QApplication>
#include <QContextMenuEvent>
#include <QCursor>
#include <QEasingCurve>
#include <QKeyEvent>
#include <QKeySequence>
#include <QMouseEvent>
#include <QPainter>
#include <QPen>
#include <QPointF>
#include <QRectF>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace washi {

namespace {

constexpr int kDprRefreshDebounceMs = 100;

QColor mixColor(const QColor &first, const QColor &second, double amount) {
    const double t = std::max(0.0, std::min(1.0, amount));
    return QColor(
        static_cast<int>(std::llround(first.red() + (second.red() - first.red()) * t)),
        static_cast<int>(std::llround(first.green() + (second.green() - first.green()) * t)),
        static_cast<int>(std::llround(first.blue() + (second.blue() - first.blue()) * t)));
}

void applyCenterScale(QPainter &painter, const QPointF &center, double scale) {
    if (std::abs(scale - 1.0) > 1e-4) {
        painter.translate(center);
        painter.scale(scale, scale);
        painter.translate(-center);
    }
}

QColor circleControlColor(const config::NoteTheme &theme) {
    return QColor(utils::isDarkColor(theme.bg)
                      ? QStringLiteral("#f0f0f0")
                      : QStringLiteral("#1a1a1a"));
}

}  // namespace

QSize circleWindowSize() {
    const int d = config::kCollapsedCircleDiameter;
    const int g = config::kShadowGutter;
    return QSize(d + 2 * g, d + 2 * g);
}

QPoint circleContextMenuPos(
    const QRect &circleRect,
    const QSize &menuSize,
    const QRect &available,
    int gap,
    int edgeMargin) {
    const int menuW = menuSize.width();
    const int menuH = menuSize.height();
    if (menuW <= 0 || menuH <= 0 || available.isEmpty()) {
        return QPoint(circleRect.right() + 1 + gap, circleRect.top());
    }

    const int mx = std::min(edgeMargin, std::max(0, (available.width() - menuW) / 2));
    const int my = std::min(edgeMargin, std::max(0, (available.height() - menuH) / 2));
    const QRect safe = available.adjusted(mx, my, -mx, -my);
    const int maxX = safe.left() + std::max(0, safe.width() - menuW);
    const int maxY = safe.top() + std::max(0, safe.height() - menuH);

    const int clampedY = std::max(safe.top(), std::min(circleRect.top(), maxY));
    const int clampedX = std::max(safe.left(), std::min(circleRect.left(), maxX));

    const QPoint candidates[] = {
        QPoint(circleRect.right() + 1 + gap, clampedY),
        QPoint(circleRect.left() - gap - menuW, clampedY),
        QPoint(clampedX, circleRect.bottom() + 1 + gap),
        QPoint(clampedX, circleRect.top() - gap - menuH),
    };
    for (const QPoint &pos : candidates) {
        const QRect r(pos, menuSize);
        if (safe.contains(r) && !r.intersects(circleRect)) {
            return pos;
        }
    }
    return QPoint(clampedX, clampedY);
}

// ---- CollapsedCircle ----

CollapsedCircle::CollapsedCircle(QWidget *parent)
    : QAbstractButton(parent),
      m_titleColor(config::themeByName(QString::fromLatin1(config::kDefaultTheme)).title),
      m_inkColor(circleControlColor(config::themeByName(QString::fromLatin1(config::kDefaultTheme)))),
      m_noteTitle(QString::fromLatin1(config::kDefaultNoteTitle)) {
    setObjectName(QStringLiteral("collapsedCircle"));
    setAttribute(Qt::WA_TranslucentBackground, true);
    setCheckable(false);
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::OpenHandCursor);
    setFixedSize(config::kCollapsedCircleDiameter, config::kCollapsedCircleDiameter);

    m_levelAnim = new QPropertyAnimation(this, "stateLevel", this);
    m_levelAnim->setDuration(config::kCollapsedCircleStateMs);
    m_levelAnim->setEasingCurve(QEasingCurve::OutCubic);

    connect(this, &QAbstractButton::clicked, this, &CollapsedCircle::onClicked);
    setNoteTitle(m_noteTitle);
}

void CollapsedCircle::updateWithShadow() {
    update();
    if (QWidget *parent = parentWidget()) {
        parent->update();
    }
}

void CollapsedCircle::setStateLevel(double value) {
    const double clamped = std::max(0.0, std::min(2.0, value));
    if (clamped == m_level) {
        return;
    }
    m_level = clamped;
    updateWithShadow();
}

void CollapsedCircle::setStateLevelImmediate(double level) {
    m_levelAnim->stop();
    m_reducedMotion = motion::reducedMotionEnabled();
    setStateLevel(level);
}

void CollapsedCircle::stopAnimations() {
    m_levelAnim->stop();
}

void CollapsedCircle::applyTheme(const config::NoteTheme &theme) {
    m_titleColor = QColor(theme.title);
    m_inkColor = circleControlColor(theme);
    update();
}

void CollapsedCircle::refreshTooltipAndA11y() {
    if (m_collapsed) {
        setToolTip(m_noteTitle);
        setAccessibleName(QStringLiteral("Collapsed note: %1").arg(m_noteTitle));
        setAccessibleDescription(
            QStringLiteral("Click, or press Enter or Space, to expand the note. Drag to move it."));
        return;
    }
    QString sc = config::shortcut(QStringLiteral("toggle_collapse"));
    if (sc.isEmpty()) {
        sc = QStringLiteral("Ctrl+Shift+M");
    }
    setToolTip(QStringLiteral("Collapse to circle (%1)").arg(sc));
    setAccessibleName(QStringLiteral("Collapse note: %1").arg(m_noteTitle));
    setAccessibleDescription(QStringLiteral("Click, or press Enter or Space, to collapse the note."));
}

void CollapsedCircle::setCollapsed(bool collapsed) {
    if (m_collapsed == collapsed) {
        return;
    }
    m_collapsed = collapsed;
    m_dragging = false;
    m_hasPressGlobal = false;
    m_hasDragOrigin = false;
    setDown(false);
    setCursor(collapsed ? Qt::OpenHandCursor : Qt::PointingHandCursor);
    refreshTooltipAndA11y();
    updateWithShadow();
}

void CollapsedCircle::setNoteFocused(bool focused) {
    if (m_noteFocused == focused) {
        return;
    }
    m_noteFocused = focused;
    updateWithShadow();
}

void CollapsedCircle::setNoteTitle(const QString &title) {
    const QString trimmed = title.trimmed();
    m_noteTitle = trimmed.isEmpty() ? QString::fromLatin1(config::kDefaultNoteTitle) : trimmed;
    refreshTooltipAndA11y();
}

bool CollapsedCircle::isInteractionActive() const {
    if (m_hasPressGlobal || m_dragging) {
        return true;
    }
    return m_contextMenu != nullptr && m_contextMenu->isVisible();
}

bool CollapsedCircle::isPointerOverCircle() const {
    if (!isVisible()) {
        return false;
    }
    if (m_hovered || underMouse()) {
        return true;
    }
    if (QApplication::platformName() == QLatin1String("xcb")) {
        return rect().contains(mapFromGlobal(QCursor::pos()));
    }
    return false;
}

void CollapsedCircle::setPinned(bool pinned) {
    m_pinned = pinned;
}

widgets::WashiMenu *CollapsedCircle::createContextMenu() {
    if (!m_contextMenu) {
        m_contextMenu = new widgets::WashiMenu(this);
        m_contextMenu->setObjectName(QStringLiteral("collapsedCircleMenu"));
    }
    m_contextMenu->clear();

    const QString chromeInk = QString::fromLatin1(theme::kMenuTextColor);
    const int iconPx = theme::kMenuIconPx;

    if (m_collapsed) {
        QAction *expandAct = m_contextMenu->addAction(
            utils::createExpandIcon(chromeInk, iconPx), QStringLiteral("Expand note"));
        connect(expandAct, &QAction::triggered, this, [this]() { emit expandRequested(); });
    } else {
        QAction *collapseAct = m_contextMenu->addAction(
            utils::createCollapseIcon(chromeInk, iconPx), QStringLiteral("Collapse note"));
        connect(collapseAct, &QAction::triggered, this, [this]() { emit collapseRequested(); });
    }

    m_contextMenu->addSeparator();
    QAction *pinAct = m_contextMenu->addAction(
        utils::createPinIcon(chromeInk, iconPx, m_pinned), QStringLiteral("Always on top"));
    pinAct->setCheckable(true);
    pinAct->setChecked(m_pinned);
    connect(pinAct, &QAction::toggled, this, [this](bool checked) {
        setPinned(checked);
        emit pinToggleRequested(checked);
    });

    m_contextMenu->addSeparator();
    QAction *closeAct = m_contextMenu->addAction(
        utils::createCloseIcon(chromeInk, iconPx), QStringLiteral("Close note"));
    connect(closeAct, &QAction::triggered, this, [this]() { emit closeRequested(); });
    return m_contextMenu;
}

void CollapsedCircle::contextMenuEvent(QContextMenuEvent *event) {
    widgets::WashiMenu *menu = createContextMenu();
    menu->ensurePolished();
    const QRect circleRect(mapToGlobal(QPoint(0, 0)), size());
    QWidget *win = window();
    QScreen *screen = QApplication::screenAt(circleRect.center());
    if (!screen && win) {
        screen = win->screen();
    }
    if (!screen) {
        screen = QApplication::primaryScreen();
    }
    const QRect available = utils::availableScreenGeometry(screen);
    const QPoint popupPos = circleContextMenuPos(circleRect, menu->sizeHint(), available);
    menu->exec(popupPos);

    if (isVisible() && !underMouse() && m_hovered) {
        m_hovered = false;
        if (!m_dragging && !m_hasPressGlobal) {
            animateLevel(0.0);
        }
    }
    if (auto *cw = qobject_cast<CollapsedCircleWindow *>(win)) {
        cw->notifyInteractionFinished();
    }
    event->accept();
}

double CollapsedCircle::currentFillAlpha() const {
    const double hover = std::min(m_level, 1.0);
    const double press = std::max(0.0, std::min(m_level - 1.0, 1.0));
    const double idleAlpha = (m_collapsed || m_noteFocused)
                                 ? config::kCollapsedCircleIdleAlpha
                                 : config::kCollapsedCircleUnfocusedAlpha;
    return idleAlpha +
           (config::kCollapsedCircleHoverAlpha - idleAlpha) * hover +
           (config::kCollapsedCirclePressedAlpha - config::kCollapsedCircleHoverAlpha) * press;
}

double CollapsedCircle::currentCircleScale() const {
    if (m_reducedMotion) {
        return 1.0;
    }
    const double hover = std::min(m_level, 1.0);
    const double press = std::max(0.0, std::min(m_level - 1.0, 1.0));
    return config::kCollapsedCircleIdleScale +
           (config::kCollapsedCircleHoverScale - config::kCollapsedCircleIdleScale) * hover +
           (config::kCollapsedCirclePressedScale - config::kCollapsedCircleHoverScale) * press;
}

std::pair<double, double> CollapsedCircle::currentIconScales() const {
    if (m_reducedMotion) {
        return {1.0, 1.0};
    }
    const double circleScale = currentCircleScale();
    const double hover = std::min(m_level, 1.0);
    const double press = std::max(0.0, std::min(m_level - 1.0, 1.0));
    const double brandScale = circleScale * (1.0 - 0.18 * hover);
    const double expandScale = circleScale * (0.78 + 0.22 * hover - 0.03 * press);
    return {brandScale, expandScale};
}

void CollapsedCircle::animateLevel(double target) {
    target = std::max(0.0, std::min(2.0, target));
    m_levelAnim->stop();
    m_reducedMotion = motion::reducedMotionEnabled();
    if (m_reducedMotion || std::abs(m_level - target) < 0.001) {
        setStateLevel(target);
        return;
    }
    const int duration =
        (target >= 1.99) ? config::kCollapsedCirclePressMs : config::kCollapsedCircleStateMs;
    m_levelAnim->setDuration(duration);
    m_levelAnim->setStartValue(m_level);
    m_levelAnim->setEndValue(target);
    m_levelAnim->start();
}

void CollapsedCircle::showEvent(QShowEvent *event) {
    QAbstractButton::showEvent(event);
}

void CollapsedCircle::hideEvent(QHideEvent *event) {
    stopAnimations();
    m_hovered = false;
    m_dragging = false;
    m_hasPressGlobal = false;
    m_hasDragOrigin = false;
    setDown(false);
    setCursor(m_collapsed ? Qt::OpenHandCursor : Qt::PointingHandCursor);
    QAbstractButton::hideEvent(event);
}

void CollapsedCircle::enterEvent(QEnterEvent *event) {
    m_hovered = true;
    if (!m_dragging && !m_hasPressGlobal && !isDown()) {
        animateLevel(1.0);
    }
    QAbstractButton::enterEvent(event);
}

void CollapsedCircle::leaveEvent(QEvent *event) {
    m_hovered = false;
    if (!m_dragging && !m_hasPressGlobal && !isDown()) {
        animateLevel(0.0);
    }
    QAbstractButton::leaveEvent(event);
}

void CollapsedCircle::mousePressEvent(QMouseEvent *event) {
    if (event->button() != Qt::LeftButton) {
        QAbstractButton::mousePressEvent(event);
        return;
    }
    m_pressGlobal = event->globalPosition().toPoint();
    m_hasPressGlobal = true;
    if (m_collapsed) {
        m_dragOrigin = window()->pos();
        m_hasDragOrigin = true;
    } else {
        m_hasDragOrigin = false;
    }
    m_dragging = false;
    animateLevel(2.0);
    QAbstractButton::mousePressEvent(event);
    event->accept();
}

void CollapsedCircle::mouseMoveEvent(QMouseEvent *event) {
    if (!m_collapsed || !m_hasPressGlobal || !(event->buttons() & Qt::LeftButton)) {
        QAbstractButton::mouseMoveEvent(event);
        return;
    }
    const QPoint globalPos = event->globalPosition().toPoint();
    const QPoint delta = globalPos - m_pressGlobal;
    if (!m_dragging) {
        const int threshold = config::kCollapsedCircleDragThresholdPx;
        if (delta.x() * delta.x() + delta.y() * delta.y() < threshold * threshold) {
            event->accept();
            return;
        }
        m_dragging = true;
        setDown(false);
        setCursor(Qt::ClosedHandCursor);
    }
    if (m_hasDragOrigin) {
        moveWindow(m_dragOrigin + delta);
    }
    event->accept();
}

void CollapsedCircle::mouseReleaseEvent(QMouseEvent *event) {
    if (event->button() != Qt::LeftButton) {
        QAbstractButton::mouseReleaseEvent(event);
        return;
    }
    const bool pressed = m_hasPressGlobal;
    const bool dragged = m_dragging;
    m_dragging = false;
    m_hasPressGlobal = false;
    m_hasDragOrigin = false;
    setCursor(m_collapsed ? Qt::OpenHandCursor : Qt::PointingHandCursor);

    const QPoint pos = event->position().toPoint();
    if (dragged) {
        m_hovered = rect().contains(pos);
        animateLevel(m_hovered ? 1.0 : 0.0);
        if (pressed) {
            emit dragFinished();
        }
        event->accept();
        return;
    }

    const bool inside = hitButton(pos);
    m_hovered = inside ? rect().contains(pos) : false;
    QAbstractButton::mouseReleaseEvent(event);
    if (!inside) {
        m_hovered = false;
        animateLevel(0.0);
    }
    event->accept();
}

void CollapsedCircle::moveWindow(const QPoint &desiredTopLeft) {
    QWidget *win = window();
    const QPoint offset = mapTo(win, QPoint(0, 0));
    QRect visible(desiredTopLeft + offset, size());
    if (QScreen *screen = QApplication::screenAt(QCursor::pos())) {
        visible = utils::clampRectToAvailable(visible, utils::availableScreenGeometry(screen));
    }
    win->move(visible.topLeft() - offset);
}

void CollapsedCircle::keyPressEvent(QKeyEvent *event) {
    if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
        if (!event->isAutoRepeat()) {
            click();
        }
        event->accept();
        return;
    }
    if (event->key() == Qt::Key_Space && !event->isAutoRepeat()) {
        animateLevel(2.0);
    }
    QAbstractButton::keyPressEvent(event);
}

void CollapsedCircle::keyReleaseEvent(QKeyEvent *event) {
    QAbstractButton::keyReleaseEvent(event);
    if (event->key() == Qt::Key_Space && !event->isAutoRepeat()) {
        if (isVisible() && !isDown()) {
            animateLevel(m_hovered ? 1.0 : 0.0);
        }
    }
}

void CollapsedCircle::focusInEvent(QFocusEvent *event) {
    QAbstractButton::focusInEvent(event);
    update();
}

void CollapsedCircle::focusOutEvent(QFocusEvent *event) {
    QAbstractButton::focusOutEvent(event);
    update();
}

void CollapsedCircle::onClicked() {
    animateLevel(m_hovered ? 1.0 : 0.0);
    update();
    if (m_collapsed) {
        emit expandRequested();
    } else {
        emit collapseRequested();
    }
}

QColor CollapsedCircle::borderColor() const {
    const double hover = std::min(m_level, 1.0);
    const double press = std::max(0.0, std::min(m_level - 1.0, 1.0));
    QColor border;
    if (m_titleColor.lightness() < 128) {
        border = mixColor(m_titleColor, QColor(QStringLiteral("#ffffff")),
                          0.30 + 0.12 * hover + 0.08 * press);
    } else {
        border = mixColor(m_titleColor, QColor(QStringLiteral("#000000")),
                          0.20 + 0.10 * hover + 0.08 * press);
    }
    if (!m_collapsed && !m_noteFocused) {
        border.setAlphaF(0.68 + 0.32 * hover);
    }
    return border;
}

void CollapsedCircle::drawScaledPixmap(
    QPainter &painter,
    const QPixmap &pixmap,
    const QPointF &center,
    const QRectF &iconRect,
    double scale,
    double opacity) const {
    if (opacity <= 0.001) {
        return;
    }
    painter.save();
    painter.setOpacity(opacity);
    applyCenterScale(painter, center, scale);
    painter.drawPixmap(iconRect.topLeft(), pixmap);
    painter.restore();
}

void CollapsedCircle::paintEvent(QPaintEvent *event) {
    Q_UNUSED(event);
    const double hover = std::min(m_level, 1.0);
    const double fillAlpha = currentFillAlpha();
    const double circleScale = currentCircleScale();
    const auto [brandScale, expandScale] = currentIconScales();
    const QPointF center(width() / 2.0, height() / 2.0);

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);

    const double inset = kCircleBorderPx / 2.0 + 0.25;
    const QRectF circle(inset, inset, width() - inset * 2.0, height() - inset * 2.0);

    QColor fill(m_titleColor);
    fill.setAlphaF(fillAlpha);
    const QColor border = borderColor();

    painter.save();
    applyCenterScale(painter, center, circleScale);
    painter.setPen(QPen(border, kCircleBorderPx));
    painter.setBrush(fill);
    painter.drawEllipse(circle);

    if (focus_ring::isFocusVisible(this)) {
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(QColor(QLatin1String(theme::kFocusRingColor)), 2.0));
        painter.drawEllipse(circle);
    }
    painter.restore();

    const QRectF iconRect(
        (width() - kCircleIconPx) / 2.0,
        (height() - kCircleIconPx) / 2.0,
        kCircleIconPx,
        kCircleIconPx);

    const double iconDpr = std::min(4.0, std::max(2.0, devicePixelRatioF() * 2.0));
    if (m_collapsed) {
        const QRectF brandRect(
            (width() - kCircleBrandIconPx) / 2.0,
            (height() - kCircleBrandIconPx) / 2.0,
            kCircleBrandIconPx,
            kCircleBrandIconPx);
        const QPixmap brand = utils::brandPixmap(kCircleBrandIconPx, m_inkColor.name(), iconDpr);
        const QPixmap expandPm = utils::iconPixmap(
            QStringLiteral("maximize"),
            m_inkColor.name(),
            kCircleIconPx,
            kCircleIconStrokeWidth,
            iconDpr);
        drawScaledPixmap(painter, brand, center, brandRect, brandScale, 1.0 - hover);
        drawScaledPixmap(painter, expandPm, center, iconRect, expandScale, hover);
    } else {
        const double press = std::max(0.0, std::min(m_level - 1.0, 1.0));
        const double minimizeScale =
            m_reducedMotion ? 1.0 : (circleScale * (1.0 - 0.03 * press));
        const double iconAlpha =
            m_noteFocused
                ? 1.0
                : (config::kCollapsedCircleUnfocusedIconAlpha +
                   (1.0 - config::kCollapsedCircleUnfocusedIconAlpha) * hover);
        const QPixmap minimizePm = utils::iconPixmap(
            QStringLiteral("minimize"),
            m_inkColor.name(),
            kCircleIconPx,
            kCircleIconStrokeWidth,
            iconDpr);
        drawScaledPixmap(
            painter, minimizePm, center, iconRect, minimizeScale, iconAlpha);
    }
}

QSize CollapsedCircle::sizeHint() const {
    return QSize(config::kCollapsedCircleDiameter, config::kCollapsedCircleDiameter);
}

QSize CollapsedCircle::minimumSizeHint() const {
    return sizeHint();
}

// ---- CollapsedCircleWindow ----

CollapsedCircleWindow::CollapsedCircleWindow(StickyNote *note)
    : QWidget(nullptr, Qt::FramelessWindowHint | Qt::Window), m_note(note) {
    m_dprRefreshTimer = new QTimer(this);
    m_dprRefreshTimer->setSingleShot(true);
    m_dprRefreshTimer->setInterval(kDprRefreshDebounceMs);
    connect(m_dprRefreshTimer, &QTimer::timeout, this, &CollapsedCircleWindow::onDprRefreshTimeout);

    setAttribute(Qt::WA_TranslucentBackground);
    setWindowTitle(QStringLiteral("Sticky Note"));
    setFixedSize(circleWindowSize());

    auto *layout = new QVBoxLayout(this);
    const int gutter = config::kShadowGutter;
    layout->setContentsMargins(gutter, gutter, gutter, gutter);
    layout->setSpacing(0);

    m_circle = new CollapsedCircle(this);
    layout->addWidget(m_circle);

    setupShortcuts();
}

void CollapsedCircleWindow::clearNote() noexcept {
    m_note = nullptr;
}

void CollapsedCircleWindow::setupShortcuts() {
    m_collapseShortcut = new QShortcut(
        QKeySequence(config::shortcut(QStringLiteral("toggle_collapse"))), this);
    m_collapseShortcut->setContext(Qt::WindowShortcut);
    connect(m_collapseShortcut, &QShortcut::activated, this, &CollapsedCircleWindow::onExpandShortcut);

    m_closeShortcut = new QShortcut(
        QKeySequence(config::shortcut(QStringLiteral("close_note"))), this);
    m_closeShortcut->setContext(Qt::WindowShortcut);
    connect(m_closeShortcut, &QShortcut::activated, this, &CollapsedCircleWindow::onCloseShortcut);

    m_newShortcut = new QShortcut(
        QKeySequence(config::shortcut(QStringLiteral("new_note"))), this);
    m_newShortcut->setContext(Qt::WindowShortcut);
    connect(m_newShortcut, &QShortcut::activated, this, &CollapsedCircleWindow::onNewShortcut);
}

void CollapsedCircleWindow::onExpandShortcut() {
    if (m_note) {
        m_note->toggleCollapseFromKeyboard();
    }
}

void CollapsedCircleWindow::onCloseShortcut() {
    if (m_note) {
        m_note->close();
    }
}

void CollapsedCircleWindow::onNewShortcut() {
    if (m_note) {
        emit m_note->newNoteRequested(m_note->themeName());
    }
}

void CollapsedCircleWindow::armKeyboardFocus() {
    m_keyboardActivationPending = true;
}

void CollapsedCircleWindow::hideFromNote() {
    m_keyboardActivationPending = false;
    if (!isVisible()) {
        return;
    }
    m_closingFromNote = true;
    hide();
    m_closingFromNote = false;
}

void CollapsedCircleWindow::hideEvent(QHideEvent *event) {
    m_keyboardActivationPending = false;
    QWidget::hideEvent(event);
}

void CollapsedCircleWindow::paintEvent(QPaintEvent *event) {
    Q_UNUSED(event);
    if (!m_circle || !m_circle->isVisible()) {
        return;
    }
    const auto &prof = config::kShadowCircle;
    QPainter p(this);
    shadow::paintCircleShadow(
        p,
        m_circle->geometry(),
        devicePixelRatioF(),
        config::kCollapsedCircleDiameter,
        config::kShadowGutter,
        prof.blur,
        prof.offsetY,
        prof.alpha,
        m_circle->currentCircleScale(),
        m_circle->currentFillAlpha());
}

void CollapsedCircleWindow::onDprRefreshTimeout() {
    if (m_note) {
        m_note->refreshForDisplayScale();
    } else {
        refreshForDisplayScale();
    }
}

QRect CollapsedCircleWindow::clampedWindowRect() const {
    const QRect rect(pos(), circleWindowSize());
    QScreen *scr = QApplication::screenAt(rect.center());
    if (!scr) {
        scr = screen();
    }
    if (!scr) {
        scr = QApplication::primaryScreen();
    }
    if (!scr) {
        return rect;
    }
    const int gutter = config::kShadowGutter;
    const QRect visible = rect.adjusted(gutter, gutter, -gutter, -gutter);
    const QRect clamped =
        utils::clampRectToAvailable(visible, utils::availableScreenGeometry(scr));
    return clamped.adjusted(-gutter, -gutter, gutter, gutter);
}

bool CollapsedCircleWindow::refreshForDisplayScale(bool force) {
    m_dprRefreshTimer->stop();
    if (m_circle->isDragging()) {
        return false;
    }

    const double curDpr = std::round(std::max(1.0, devicePixelRatioF()) * 1000.0) / 1000.0;
    const bool dprChanged = m_hasLastDpr && std::abs(curDpr - m_lastDpr) > 0.01;
    const auto nativeSize = xwm::nativeWindowSize(this);
    const int expW = std::max(1, static_cast<int>(std::llround(width() * curDpr)));
    const int expH = std::max(1, static_cast<int>(std::llround(height() * curDpr)));
    const bool nativeMismatch =
        nativeSize.has_value() &&
        (std::abs(nativeSize->width() - expW) > 2 ||
         std::abs(nativeSize->height() - expH) > 2);

    if (!force && !dprChanged && !nativeMismatch) {
        m_lastDpr = curDpr;
        m_hasLastDpr = true;
        if (isVisible() && (!m_note || m_note->isCollapsed())) {
            const QRect target = clampedWindowRect();
            if (target.topLeft() != pos()) {
                move(target.topLeft());
            }
        }
        return false;
    }

    m_lastDpr = curDpr;
    m_hasLastDpr = true;
    const QRect target = clampedWindowRect();

    if (!isVisible()) {
        if (windowHandle() != nullptr) {
            destroy(true, true);
            setMinimumSize(1, 1);
            setMaximumSize(16777215, 16777215);
            setFixedSize(circleWindowSize());
            setGeometry(target);
        }
        return true;
    }

    const bool wasActive = isActiveWindow();
    m_closingFromNote = true;
    hide();
    destroy(true, true);
    setMinimumSize(1, 1);
    setMaximumSize(16777215, 16777215);
    setFixedSize(circleWindowSize());
    setGeometry(target);

    xwm::MapPrepareOptions opts;
    opts.above = m_note ? m_note->effectiveCircleAbove() : m_circle->isPinned();
    opts.skipTaskbar = m_note ? m_note->effectiveCircleSkipTaskbar() : false;
    opts.forgetGravity = true;
    xwm::prepareWindowForMap(this, opts);

    if (wasActive) {
        show();
    } else {
        xwm::showWithoutActivating(this, !opts.above);
    }
    m_circle->update();
    update();
    m_closingFromNote = false;
    return true;
}

bool CollapsedCircleWindow::event(QEvent *event) {
    if (compat::isDevicePixelRatioChangeEvent(event)) {
        m_dprRefreshTimer->start();
    }
    return QWidget::event(event);
}

void CollapsedCircleWindow::showEvent(QShowEvent *event) {
    QWidget::showEvent(event);
    m_lastDpr = std::round(std::max(1.0, devicePixelRatioF()) * 1000.0) / 1000.0;
    m_hasLastDpr = true;
    const auto &prof = config::kShadowCircle;
    shadow::circleShadowPixmap(
        devicePixelRatioF(),
        config::kCollapsedCircleDiameter,
        config::kShadowGutter,
        prof.blur,
        prof.offsetY,
        prof.alpha);

    const qulonglong wid = static_cast<qulonglong>(winId());
    const bool alreadyPrepared =
        wid != 0 &&
        property("_washi_prepared_win_id").toULongLong() == wid &&
        property("_washi_prepared_forget_gravity").toBool();
    if (!alreadyPrepared) {
        xwm::setForgetGravity(this);
        xwm::disableMaximize(this);
    }
    xwm::setCircleInputShape(
        this, config::kShadowGutter, config::kCollapsedCircleDiameter);

    if (m_note && m_note->isCollapsed()) {
        m_note->notifyOpened();
    }

    QTimer::singleShot(0, this, [this]() {
        if (!isVisible()) {
            return;
        }
        xwm::setCircleInputShape(
            this, config::kShadowGutter, config::kCollapsedCircleDiameter);
        if (!m_note) {
            return;
        }
        if (m_note->effectiveCircleAbove() && !xwm::hasPendingQuietMap(this)) {
            xwm::setAlwaysOnTop(this, true);
        }
        if (m_note->effectiveCircleSkipTaskbar()) {
            xwm::setSkipTaskbar(this, true);
        }
    });
}

void CollapsedCircleWindow::notifyInteractionFinished() {
    if (m_note) {
        m_note->onCircleDeactivated();
    }
}

void CollapsedCircleWindow::changeEvent(QEvent *event) {
    QWidget::changeEvent(event);
    if (event->type() == QEvent::ActivationChange) {
        if (isActiveWindow()) {
            if (m_keyboardActivationPending) {
                m_keyboardActivationPending = false;
                focus_ring::setKeyboardNavigation(true);
                m_circle->setFocus(Qt::ShortcutFocusReason);
                m_circle->update();
            }
        } else if (m_note) {
            m_note->onCircleDeactivated();
        }
    } else if (event->type() == QEvent::WindowStateChange) {
        const Qt::WindowStates bad = Qt::WindowMaximized | Qt::WindowFullScreen;
        if (windowState() & bad) {
            QTimer::singleShot(0, this, [this, bad]() {
                setWindowState(windowState() & ~bad);
            });
        }
    }
}

void CollapsedCircleWindow::closeEvent(QCloseEvent *event) {
    if (!m_closingFromNote && m_note) {
        m_closingFromNote = true;
        m_note->close();
        m_closingFromNote = false;
    }
    QWidget::closeEvent(event);
}

}  // namespace washi
