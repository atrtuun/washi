#pragma once

#include "config.h"

#include <QColor>
#include <QFrame>
#include <QHBoxLayout>
#include <QImage>
#include <QLabel>
#include <QList>
#include <QMetaObject>
#include <QPoint>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QSlider>
#include <QString>
#include <QTimer>
#include <QWidget>

#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <utility>

class QButtonGroup;
class QHideEvent;
class QMoveEvent;
class QWindow;

namespace washi {

class StickyNote;

class DecoratorThumbnailCard : public QFrame {
    Q_OBJECT
public:
    explicit DecoratorThumbnailCard(
        const QString &decoratorId,
        const QString &imagePath,
        bool isSelected = false,
        bool isCustom = false,
        const QString &previewBgColor = {},
        QWidget *parent = nullptr,
        bool deferThumbnail = false);

    const QString &decoratorId() const noexcept { return m_decoratorId; }
    const QString &imagePath() const noexcept { return m_imagePath; }
    bool isSelected() const noexcept { return m_isSelected; }
    bool isCustom() const noexcept { return m_isCustom; }
    const QColor &previewBgColor() const noexcept { return m_previewBgColor; }
    bool hasThumbnail() const noexcept { return m_hasThumbPixmap; }
    bool hasThumbnailForDpr(double dpr) const noexcept;

    void setSelected(bool selected);
    void setPreviewBgColor(const QColor &color);
    void ensureThumbnailLoaded();
    void applyThumbnailImage(const QImage &image, double dpr);
    QPushButton *deleteButton() const noexcept { return m_delBtn; }

signals:
    void clicked(const QString &decoratorId);
    void deleteRequested(const QString &decoratorId);
    void navigateRequested(int delta);

protected:
    bool event(QEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void focusInEvent(QFocusEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    void setupUi();
    void refreshThumbnailPixmap(bool force = false);
    void applyStyle();
    void syncDeleteButtonVisibility();

    QString m_decoratorId;
    QString m_imagePath;
    bool m_isSelected = false;
    bool m_isCustom = false;
    QColor m_previewBgColor;
    QLabel *m_imgLabel = nullptr;
    QPushButton *m_delBtn = nullptr;
    double m_lastThumbDpr = 0.0;
    bool m_hasThumbPixmap = false;
    bool m_deferThumbnail = false;
};

class HorizontalPreviewScrollArea : public QScrollArea {
    Q_OBJECT
public:
    explicit HorizontalPreviewScrollArea(QWidget *parent = nullptr);

protected:
    void wheelEvent(QWheelEvent *event) override;
};

class DecoratorPickerDialog : public QWidget {
    Q_OBJECT
public:
    explicit DecoratorPickerDialog(
        const QString &currentDecoratorId = QString::fromLatin1(config::kDefaultDecorator),
        double currentSize = config::kDefaultDecoratorSize,
        double currentOpacity = config::kDefaultDecoratorOpacity,
        const QString &currentAnchor = QString::fromLatin1(config::kDefaultDecoratorAnchor),
        bool currentFlipH = config::kDefaultDecoratorFlipH,
        bool currentFlipV = config::kDefaultDecoratorFlipV,
        const QString &previewBgColor = {},
        QWidget *parent = nullptr);
    ~DecoratorPickerDialog() override;

    const QString &currentDecorator() const noexcept { return m_currentDecoratorId; }
    double currentSize() const noexcept { return m_currentSize; }
    double currentOpacity() const noexcept { return m_currentOpacity; }
    const QString &currentAnchor() const noexcept { return m_currentAnchor; }
    bool currentFlipH() const noexcept { return m_currentFlipH; }
    bool currentFlipV() const noexcept { return m_currentFlipV; }
    const QColor &previewBgColor() const noexcept { return m_previewBgColor; }
    StickyNote *ownerNote() const noexcept;
    bool wasDismissedExternally() const noexcept { return m_dismissedExternally; }

    QList<DecoratorThumbnailCard *> thumbnailCards() const { return m_cards; }
    const std::map<QString, QPushButton *> &anchorButtons() const noexcept {
        return m_anchorButtons;
    }
    QSlider *sizeSlider() const noexcept { return m_sizeSlider; }
    QSlider *opacitySlider() const noexcept { return m_opacitySlider; }
    QPushButton *flipHButton() const noexcept { return m_flipHBtn; }
    QPushButton *flipVButton() const noexcept { return m_flipVBtn; }
    QPushButton *offButton() const noexcept { return m_offBtn; }
    QPushButton *addButton() const noexcept { return m_addBtn; }
    QPushButton *closeButton() const noexcept { return m_closeBtn; }
    QScrollArea *previewScrollArea() const noexcept { return m_scrollArea; }

    using DeleteConfirmCallback = std::function<bool(const QString &decoratorId, int noteCount)>;

    void selectDecorator(const QString &decoratorId);
    void deleteCustomById(const QString &decoratorId);
    void refreshThumbnails();
    void setDeleteConfirmCallback(DeleteConfirmCallback cb) {
        m_deleteConfirmCallback = std::move(cb);
    }

public slots:
    void setOwnerNote(washi::StickyNote *note);
    void setPreviewBgColor(const QString &colorSpec);

signals:
    void configChanged(
        const QString &decType,
        double size,
        double opacity,
        const QString &anchor,
        bool flipH,
        bool flipV);
    void decoratorSelected(const QString &decType);
    void customDecoratorDeleted(const QString &decoratorId);
    void dismissed();

protected:
    bool eventFilter(QObject *obj, QEvent *event) override;
    void changeEvent(QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void moveEvent(QMoveEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void closeEvent(QCloseEvent *event) override;

private slots:
    void onDecoratorPicked(const QString &decoratorId);
    void onDeleteCustomDecorator(const QString &decoratorId);
    void onAddCustomClicked();
    void onAnchorClicked(const QString &anchorId);
    void onSizeSliderChanged(int val);
    void onOpacitySliderChanged(int val);
    void toggleFlipH();
    void toggleFlipV();
    void onTurnOffClicked();
    void onAppFocusWindowChanged(QWindow *window);
    void onAppStateChanged(Qt::ApplicationState state);
    void checkOutsideDismiss();
    void onSystemMoveSettled();

private:
    enum class ThumbnailScrollMode { PreserveScroll, EnsureSelected };
    struct ModalChildGuard;
    struct ThumbnailWorker;

    void setupUi();
    void installOutsideDismissTracking();
    void removeOutsideDismissTracking();
    void scheduleOutsideDismissCheck();
    void dismissFromOutside();
    bool isWidgetInFamily(QWidget *widget) const;
    bool isWindowInFamily(QWindow *window) const;
    bool isFocusWithinFamily() const;
    bool isActivelyInteracting() const;
    void focusAdjacentCard(DecoratorThumbnailCard *fromCard, int delta);
    void focusAnchorByIndex(int index);
    void refreshAnchorButtons();
    void refreshFlipButtons();
    void syncControlsEnabled();
    void emitConfigChange();
    DecoratorThumbnailCard *syncThumbnailSelection();
    void refreshThumbnailsWithFocus(
        const QString &focusModality,
        ThumbnailScrollMode scrollMode = ThumbnailScrollMode::PreserveScroll);
    void cancelBackgroundThumbnails();
    void loadVisibleThumbnails();
    void scheduleDeferredThumbnails();
    void enqueueThumbnailJob(DecoratorThumbnailCard *card, bool prioritizeFront);
    bool confirmDeleteCustomDecorator(const QString &decoratorId, int noteCount);
    static QString anchorLabel(const QString &anchorId);

    QString m_currentDecoratorId;
    double m_currentSize = config::kDefaultDecoratorSize;
    double m_currentOpacity = config::kDefaultDecoratorOpacity;
    QString m_currentAnchor;
    bool m_currentFlipH = false;
    bool m_currentFlipV = false;
    QColor m_previewBgColor;

    bool m_isDragging = false;
    QPoint m_dragStartPos;
    QPoint m_dragStartGeo;

    QPushButton *m_closeBtn = nullptr;
    QFrame *m_libraryFrame = nullptr;
    QWidget *m_thumbnailContainer = nullptr;
    QHBoxLayout *m_thumbnailLayout = nullptr;
    HorizontalPreviewScrollArea *m_scrollArea = nullptr;
    QPushButton *m_addBtn = nullptr;

    QFrame *m_controlsFrame = nullptr;
    QLabel *m_anchorValLbl = nullptr;
    QButtonGroup *m_anchorGroup = nullptr;
    std::map<QString, QPushButton *> m_anchorButtons;
    QLabel *m_sizeValLbl = nullptr;
    QSlider *m_sizeSlider = nullptr;
    QLabel *m_opacityValLbl = nullptr;
    QSlider *m_opacitySlider = nullptr;
    QPushButton *m_flipHBtn = nullptr;
    QPushButton *m_flipVBtn = nullptr;
    QPushButton *m_offBtn = nullptr;

    QList<DecoratorThumbnailCard *> m_cards;
    DeleteConfirmCallback m_deleteConfirmCallback;
    std::unique_ptr<ThumbnailWorker> m_thumbWorker;
    std::uint64_t m_thumbLoadGen = 0;
    bool m_pendingInitialScroll = false;

    QPointer<StickyNote> m_ownerNote;
    QMetaObject::Connection m_ownerThemeConn;
    QMetaObject::Connection m_focusWindowConn;
    QMetaObject::Connection m_appStateConn;
    QTimer *m_outsideDismissTimer = nullptr;
    QTimer *m_systemMoveTimer = nullptr;
    bool m_systemMoveActive = false;
    bool m_outsideTrackingInstalled = false;
    bool m_pendingOutsidePress = false;
    bool m_dismissedExternally = false;
    bool m_isClosing = false;
    int m_modalChildDepth = 0;
    std::chrono::steady_clock::time_point m_suppressNullFocusUntil{};
};

}  // namespace washi
