#pragma once

#include "config.h"

#include <QByteArray>
#include <QColor>
#include <QList>
#include <QPoint>
#include <QPointer>
#include <QRect>
#include <QShortcut>
#include <QSize>
#include <QString>
#include <QTextBlock>
#include <QTextBlockFormat>
#include <QTextCursor>
#include <QTimer>
#include <QWidget>

#include <chrono>
#include <functional>
#include <optional>

class QVBoxLayout;

namespace washi {

class CollapsedCircle;
class CollapsedCircleWindow;
class NoteDecorator;
class NoteTextEdit;

namespace note_widgets {
class FindBar;
class FormatBar;
class OptionsPanel;
class OverlayScrollBar;
class TitleBar;
}  // namespace note_widgets

namespace widgets {
class ResizeCornerHint;
class RoundedHairlineOverlay;
}

QString plainTextFromContent(const QString &content);
QSize defaultNoteSize();

QRect circleWindowRect(const QPoint &center, const QRect &available);
QRect clampCircleWindowToAvailable(const QRect &circleWindow, const QRect &available);
QString chooseCollapseAnchor(
    const QRect &expanded,
    const QRect &available,
    const QString &preferredAnchor = QString::fromLatin1(config::kDefaultCollapsedCircleAnchor));
QString chooseExpandAnchor(
    const QRect &circleRect,
    const QSize &size,
    const QRect &available);
QRect circleRectForExpanded(
    const QRect &expanded,
    const QRect &available,
    const QString &anchor = {});
QRect expandedRectForCircle(
    const QRect &circleRect,
    const QSize &size,
    const QRect &available,
    const QString &anchor = {});
QRect decoratorPickerRect(
    const QRect &noteVis,
    const QSize &pickerSize,
    const QRect &available,
    const QRect &circleVis = {},
    int gap = 10);

struct StickyNoteInit {
    QString noteId;
    QString content;
    QByteArray geometryData;
    QString theme = QString::fromLatin1(config::kDefaultTheme);
    bool collapsed = false;
    std::optional<QString> title;
    std::optional<QString> lastEdited;
    bool pinned = false;
    bool hideFromDock = false;
    QString decorated = QString::fromLatin1(config::kDefaultDecorator);
    double decoratorSize = config::kDefaultDecoratorSize;
    double decoratorOpacity = config::kDefaultDecoratorOpacity;
    QString decoratorAnchor = QString::fromLatin1(config::kDefaultDecoratorAnchor);
    bool decoratorFlipH = config::kDefaultDecoratorFlipH;
    bool decoratorFlipV = config::kDefaultDecoratorFlipV;
    int expandedWidth = 0;
    int expandedHeight = 0;
    bool keepOnDesktop = false;
    std::optional<bool> autoCollapseOnBlur;
    bool alreadyOpenInDb = false;
    std::optional<int> noteFontSize;
};

class StickyNote : public QWidget {
    Q_OBJECT
public:
    using DecoratorPickerFactory = std::function<QWidget *(StickyNote *)>;

    explicit StickyNote(const StickyNoteInit &init = StickyNoteInit{}, QWidget *parent = nullptr);
    ~StickyNote() override;

    static void setDecoratorPickerFactory(DecoratorPickerFactory factory);

    const QString &noteId() const noexcept { return m_noteId; }
    const QString &themeName() const noexcept { return m_themeName; }
    const QString &title() const noexcept { return m_title; }
    const QString &lastEdited() const noexcept { return m_lastEdited; }
    bool isCollapsed() const noexcept { return m_isCollapsed; }
    bool isFocused() const noexcept { return m_isFocused; }
    bool isPinned() const noexcept { return m_isPinned; }
    bool isKeepOnDesktop() const noexcept { return m_keepOnDesktop; }
    bool expandedUiBuilt() const noexcept { return m_expandedUiBuilt; }
    bool isDecorated() const noexcept { return m_decoratorType != QLatin1String("none"); }

    const QString &decoratorType() const noexcept { return m_decoratorType; }
    double decoratorSize() const noexcept { return m_decoratorSize; }
    double decoratorOpacity() const noexcept { return m_decoratorOpacity; }
    const QString &decoratorAnchor() const noexcept { return m_decoratorAnchor; }
    bool decoratorFlipH() const noexcept { return m_decoratorFlipH; }
    bool decoratorFlipV() const noexcept { return m_decoratorFlipV; }

    bool isEmpty() const;
    QWidget *activeWindow();
    bool isNoteVisible();

    CollapsedCircleWindow *liveCircleWindow() const;
    CollapsedCircleWindow *circleWindow();
    CollapsedCircle *circle();

    QWidget *bgWidget() const noexcept { return m_bgWidget; }
    note_widgets::TitleBar *titleBar() const noexcept { return m_titleBar; }
    NoteTextEdit *textEdit() const noexcept { return m_textEdit; }
    note_widgets::FormatBar *formatBar() const noexcept { return m_formatBar; }
    note_widgets::OverlayScrollBar *scrollOverlay() const noexcept { return m_scrollOverlay; }
    NoteDecorator *decorator() const noexcept { return m_decorator; }
    widgets::ResizeCornerHint *resizeHint() const noexcept { return m_resizeHint; }
    widgets::RoundedHairlineOverlay *borderOverlay() const noexcept { return m_borderOverlay; }
    note_widgets::FindBar *findBar();
    note_widgets::OptionsPanel *optionsPanel() const noexcept;

    void present(bool focus = false, bool expand = false, bool raiseIfUnfocused = false);
    void setFocused(bool focused);
    void setKeepOnDesktop(bool enabled);
    void setAutoCollapseOnBlur(bool enabled);
    void setHiddenFromDock(bool hidden);
    void setNoteFontSize(int pointSize);
    void reapplyInitialPosition();

    void toggleCollapse();
    void toggleCollapseFromKeyboard();
    void collapseImmediately();
    bool refreshForDisplayScale(bool force = false);

    void notifyOpened();
    void onCircleDeactivated();
    bool effectiveCircleAbove() const;
    bool effectiveCircleSkipTaskbar() const;
    bool effectiveNoteAbove() const;

    void save(bool force = false, std::optional<bool> isOpenOverride = std::nullopt);
    void discardAndClose();
    void markOpenInDb(bool open = true);
    void attachDecoratorPicker(QWidget *picker);
    QWidget *decoratorPicker() const noexcept { return m_decoratorPicker.data(); }
    bool widgetBelongsToNote(QWidget *widget) const;
    bool windowBelongsToNote(QWindow *qwindow) const;
    bool isActivelyResizingOrMoving() const;

public slots:
    void onDecoratorPickerClosed(QWidget *picker, bool restoreFocus = false);
    void openFindBar();
    void closeFindBar(bool restoreFocus = true);
    void findNext();
    void findPrevious();
    void onDecoratorConfigChanged(
        const QString &decType,
        double size,
        double opacity,
        const QString &anchor,
        bool flipH = false,
        bool flipV = false);
    void onDecoratorChanged(const QString &decType);
    void toggleDecorator(bool enabled);

signals:
    void noteDeleted(const QString &noteId);
    void newNoteRequested(const QString &themeName);
    void notesListRequested();
    void noteSaved(const QString &noteId);
    void noteClosed(const QString &noteId);
    void noteOpened(const QString &noteId);
    void titleChanged(const QString &noteId, const QString &newTitle);
    void themeChanged(const QString &themeName);
    void decoratorPickerRequested();

protected:
    bool event(QEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void changeEvent(QEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    bool eventFilter(QObject *obj, QEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void moveEvent(QMoveEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void closeEvent(QCloseEvent *event) override;

private slots:
    void autosaveTick();
    void maybeAutoCollapseOnBlur();
    void onCircleHideSettle();
    void completeInitialPlacement();
    void onSystemMoveSettled();
    void onAppFocusWindowChanged(QWindow *window);
    void onPinToggled(bool pinned);
    void onKeepOnDesktopToggled(bool enabled);
    void handleDelete();
    void showOptionsPanel();
    void showDecoratorPicker();
    void closeOptionsPanel();
    void onPanelDismissed(washi::note_widgets::OptionsPanel *panel);
    void onDecoratorPickerDismissed();
    void changeTheme(const QString &themeName);
    void onTitleCommitted(const QString &rawText);
    void focusBodyAfterTitleEdit();
    void onBodyChanged();
    void refreshFormatBar();
    void toggleBold();
    void toggleItalic();
    void toggleUnderline();
    void toggleStrike();
    void toggleBulletList();
    void toggleNumberedList();
    void toggleChecklist();
    void onCircleDragFinished();
    void onCirclePinToggle(bool pinned);
    void lockSizeSlot();

private:
    enum ResizeZone {
        ZoneNone = 0,
        ZoneN,
        ZoneNE,
        ZoneE,
        ZoneSE,
        ZoneS,
        ZoneSW,
        ZoneW,
        ZoneNW,
    };

    void ensureExpandedUi();
    void setupUi();
    void setupShortcuts();
    void setupAutosave();
    void attachChildFilters(const QList<QWidget *> &widgets);
    void applyExpandedShadow();
    void applyTheme(const config::NoteTheme &theme);
    void applyNoteFont();
    void refreshTitleDisplay();
    void refreshPinTooltip();
    void markDirty(bool debounce = true);

    bool isFormatBarAllowed(std::optional<int> width = std::nullopt) const;
    void syncFormatBarVisibility(std::optional<int> width = std::nullopt);
    void setBarsFocused(bool focused, std::optional<int> width = std::nullopt);
    void updateCompactHeader(std::optional<int> width = std::nullopt);
    void updateResizeHintGeometry();
    void updateDecoratorGeometry();

    QRect availableRectAt(const QPoint &globalPos) const;
    QRect effectiveNoteRect() const;
    QRect restoredCircleRect() const;
    void restoreCollapsedCircleGeometry(const QByteArray &geometryData);
    void syncWmAboveState();
    bool willAutoCollapseOnBlur() const;
    bool shouldHideCircleWhenUnfocused() const;
    bool shouldShowExpandedCircle() const;
    void showExpandedCircleNoActivate();
    void syncCircleVisibility(bool allowDefer = false);
    void raiseExpandedPair();
    void syncCircleToNote(bool show = false);
    void pinForCollapse();
    void applyExpandedGeometry(const QRect &target);
    void showCircleWindow(const QRect &target, bool activate = true);
    void scheduleCollapsedSurfaceRelease();
    void collapse();
    void expand();
    QSize savedExpandedSize();

    void connectFocusTracking();
    void disconnectFocusTracking();
    QList<QWidget *> ownedRoots() const;
    bool widgetBelongsToCircle(QWidget *widget) const;
    bool isCircleInteractionActive() const;
    bool hasVisibleInspectorOrMenu() const;
    bool isFocusWithinNoteFamily() const;
    bool shouldAutoCollapseOnBlur() const;
    void scheduleBlurCollapse();

    void cancelInitialPlacementWait();
    void maybeFinishInitialPlacement();
    void applyRestoredGeometry(const QByteArray &geo);

    void closeDecoratorPicker();
    note_widgets::FindBar *ensureFindBar();
    void refreshFindMatches(bool scrollToMatch);
    void applyFindHighlights(bool scrollToMatch);

    QList<QTextBlock> selectedBlocks(const QTextCursor &cursor) const;
    QList<QTextBlock> selectedListBlocks(const QTextCursor &cursor) const;
    void setMarkers(const QTextCursor &cursor, QTextBlockFormat::MarkerType marker);
    void setListOrdered(const QTextCursor &cursor, bool ordered);
    void removeList(QTextCursor &cursor);
    void finishListCommand();

    bool isInteractiveWidget(QWidget *widget, const std::optional<QPoint> &gpos = std::nullopt) const;
    void setResizeCursor(Qt::CursorShape cursor);
    void clearResizeCursor();
    ResizeZone getResizeZone(const QPoint &local) const;
    void lockSize(std::optional<int> width = std::nullopt, std::optional<int> height = std::nullopt);
    void unlockSizeForResize();
    QWidget *widgetAtGlobal(const QPoint &gpos) const;
    bool tryStartResize(const QPoint &gpos);
    void clearPendingDrag();
    bool isTitleDragTarget(QObject *obj) const;
    bool tryStartDrag(const QPoint &gpos, QObject *obj);
    bool handleMouseMove(const QPoint &gpos, Qt::MouseButtons buttons);
    bool handleMouseRelease();
    void doResize(const QPoint &gpos);

    QString m_noteId;
    bool m_isBeingDeleted = false;
    bool m_isClosing = false;
    bool m_isDirty = false;
    bool m_openInDb = false;
    bool m_initialCollapsed = false;
    bool m_initialMapPrepared = false;
    bool m_initialCirclePrepared = false;
    QPoint m_initialCirclePos;
    QString m_themeName;
    bool m_isPinned = false;
    std::optional<bool> m_pinnedBeforeCollapse;
    bool m_hideFromDock = false;
    bool m_keepOnDesktop = false;
    bool m_autoCollapseOnBlur = true;
    int m_fontSize = config::kFontSize;

    QString m_decoratorType;
    double m_decoratorSize = config::kDefaultDecoratorSize;
    double m_decoratorOpacity = config::kDefaultDecoratorOpacity;
    QString m_decoratorAnchor;
    bool m_decoratorFlipH = false;
    bool m_decoratorFlipV = false;

    bool m_isCollapsed = false;
    bool m_isFocused = false;
    bool m_activatedByClick = false;
    QSize m_expandedSize;
    QSize m_preCollapseSize;
    std::optional<QRect> m_preCollapseRect;
    QRect m_collapseTarget;
    std::optional<QRect> m_dockedCircleRect;
    QString m_circleAnchor;
    std::optional<QPoint> m_lastExpandedPos;
    bool m_isTransitioning = false;
    bool m_circleMovedSinceCollapse = false;
    QPointer<QWidget> m_focusBeforeCollapse;
    bool m_hasBeenShown = false;
    bool m_awaitingInitialPlacement = false;
    bool m_initialPlacementMoved = false;
    bool m_initialPlacementPainted = false;

    QPointer<note_widgets::OptionsPanel> m_optionsPanel;
    QPointer<QWidget> m_decoratorPicker;
    bool m_decoratorPickerActive = false;
    note_widgets::FindBar *m_findBar = nullptr;
    struct FindBarTheme {
        QString bg;
        QString textColor;
        QString btnColor;
        bool isDark = false;
        QString sepColor;
    };
    std::optional<FindBarTheme> m_findBarTheme;
    QList<QPair<int, int>> m_findMatches;
    int m_findCurrentIndex = -1;
    int m_findAnchorPos = 0;

    bool m_titleIsDefault = true;
    QString m_title;
    QString m_lastEdited;

    ResizeZone m_resizeZone = ZoneNone;
    bool m_isResizing = false;
    QPoint m_resizeStartGlobal;
    QRect m_resizeStartGeo;
    bool m_hasOverrideCursor = false;
    std::optional<Qt::CursorShape> m_currentResizeCursor;
    std::optional<QRect> m_lastDecoratorGeo;
    std::optional<QRect> m_lastSyncedNoteRect;

    bool m_dragPending = false;
    QPointer<QObject> m_dragPendingObj;
    bool m_isDragging = false;
    QPoint m_dragStartGlobal;
    QPoint m_dragStartWindowPos;
    bool m_systemMoveActive = false;
    std::chrono::steady_clock::time_point m_lastResizeEventTs{};
    bool m_focusSignalConnected = false;

    QByteArray m_geometryToRestore;
    bool m_isRestoring = false;
    bool m_applyingRestoredGeometry = false;
    std::optional<QPoint> m_initialPosition;

    QTimer *m_blurCollapseTimer = nullptr;
    QTimer *m_circleHideTimer = nullptr;
    QTimer *m_initialPlacementTimer = nullptr;
    QTimer *m_systemMoveTimer = nullptr;
    QTimer *m_saveDebounce = nullptr;
    QTimer *m_autosaveTimer = nullptr;
    bool m_sizeUnlocked = false;
    QTimer *m_relockTimer = nullptr;
    double m_lastDpr = 0.0;
    bool m_hasLastDpr = false;
    QTimer *m_dprRefreshTimer = nullptr;

    QString m_deferredContent;
    bool m_expandedUiBuilt = false;
    QPointer<CollapsedCircleWindow> m_circleWin;
    QPointer<CollapsedCircle> m_circleWidget;

    QWidget *m_bgWidget = nullptr;
    QVBoxLayout *m_bgLayout = nullptr;
    note_widgets::TitleBar *m_titleBar = nullptr;
    NoteTextEdit *m_textEdit = nullptr;
    note_widgets::OverlayScrollBar *m_scrollOverlay = nullptr;
    note_widgets::FormatBar *m_formatBar = nullptr;
    NoteDecorator *m_decorator = nullptr;
    widgets::ResizeCornerHint *m_resizeHint = nullptr;
    widgets::RoundedHairlineOverlay *m_borderOverlay = nullptr;

    QShortcut *m_collapseShortcut = nullptr;
    QShortcut *m_findShortcut = nullptr;
    QShortcut *m_renameShortcut = nullptr;
};

}  // namespace washi
