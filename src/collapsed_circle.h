#pragma once

#include "config.h"

#include <QAbstractButton>
#include <QColor>
#include <QPixmap>
#include <QPoint>
#include <QPointer>
#include <QPropertyAnimation>
#include <QRect>
#include <QShortcut>
#include <QSize>
#include <QString>
#include <QTimer>
#include <QWidget>

#include <utility>

namespace washi {

class StickyNote;
namespace widgets {
class WashiMenu;
}

inline constexpr int kCircleIconPx = 24;
inline constexpr double kCircleIconStrokeWidth = 1.4;
inline constexpr int kCircleBrandIconPx = 24;
inline constexpr double kCircleBorderPx = 1.5;

QSize circleWindowSize();

QPoint circleContextMenuPos(
    const QRect &circleRect,
    const QSize &menuSize,
    const QRect &available,
    int gap = config::kCollapsedCircleGapPx,
    int edgeMargin = config::kMenuEdgeMarginPx);

class CollapsedCircle : public QAbstractButton {
    Q_OBJECT
    Q_PROPERTY(double stateLevel READ stateLevel WRITE setStateLevel)
public:
    explicit CollapsedCircle(QWidget *parent = nullptr);

    double stateLevel() const noexcept { return m_level; }
    void setStateLevel(double value);
    void setStateLevelImmediate(double level);
    void stopAnimations();

    void applyTheme(const config::NoteTheme &theme);
    QColor iconColor() const noexcept { return m_inkColor; }
    void setCollapsed(bool collapsed);
    bool isCollapsed() const noexcept { return m_collapsed; }

    void setNoteFocused(bool focused);
    bool isNoteFocused() const noexcept { return m_noteFocused; }

    void setNoteTitle(const QString &title);
    const QString &noteTitle() const noexcept { return m_noteTitle; }

    bool isDragging() const noexcept { return m_dragging; }
    bool isInteractionActive() const;
    bool isPointerOverCircle() const;

    void setPinned(bool pinned);
    bool isPinned() const noexcept { return m_pinned; }

    widgets::WashiMenu *contextMenu() const noexcept { return m_contextMenu; }

    double currentFillAlpha() const;
    double currentCircleScale() const;
    std::pair<double, double> currentIconScales() const;

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

signals:
    void collapseRequested();
    void expandRequested();
    void dragFinished();
    void pinToggleRequested(bool pinned);
    void closeRequested();

protected:
    void contextMenuEvent(QContextMenuEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void keyReleaseEvent(QKeyEvent *event) override;
    void focusInEvent(QFocusEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

private slots:
    void onClicked();

private:
    void updateWithShadow();
    void refreshTooltipAndA11y();
    widgets::WashiMenu *createContextMenu();
    void animateLevel(double target);
    void moveWindow(const QPoint &desiredTopLeft);
    QColor borderColor() const;
    void drawScaledPixmap(
        QPainter &painter,
        const QPixmap &pixmap,
        const QPointF &center,
        const QRectF &iconRect,
        double scale,
        double opacity) const;

    QColor m_titleColor;
    QColor m_inkColor;
    QString m_noteTitle;
    bool m_collapsed = true;
    bool m_noteFocused = true;
    double m_level = 0.0;
    bool m_hovered = false;
    bool m_pinned = false;
    bool m_reducedMotion = false;
    widgets::WashiMenu *m_contextMenu = nullptr;
    bool m_hasPressGlobal = false;
    QPoint m_pressGlobal;
    bool m_hasDragOrigin = false;
    QPoint m_dragOrigin;
    bool m_dragging = false;
    QPropertyAnimation *m_levelAnim = nullptr;
};

class CollapsedCircleWindow : public QWidget {
    Q_OBJECT
public:
    explicit CollapsedCircleWindow(StickyNote *note = nullptr);

    CollapsedCircle *circle() const noexcept { return m_circle; }
    void clearNote() noexcept;

    void armKeyboardFocus();
    void hideFromNote();
    void notifyInteractionFinished();
    bool refreshForDisplayScale(bool force = false);

protected:
    bool event(QEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void changeEvent(QEvent *event) override;
    void closeEvent(QCloseEvent *event) override;

private slots:
    void onDprRefreshTimeout();
    void onExpandShortcut();
    void onCloseShortcut();
    void onNewShortcut();

private:
    void setupShortcuts();
    QRect clampedWindowRect() const;

    QPointer<StickyNote> m_note;
    CollapsedCircle *m_circle = nullptr;
    bool m_closingFromNote = false;
    bool m_keyboardActivationPending = false;
    double m_lastDpr = 0.0;
    bool m_hasLastDpr = false;
    QTimer *m_dprRefreshTimer = nullptr;
    QShortcut *m_collapseShortcut = nullptr;
    QShortcut *m_closeShortcut = nullptr;
    QShortcut *m_newShortcut = nullptr;
};

}  // namespace washi
