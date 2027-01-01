#pragma once

#include "config.h"
#include "widgets.h"

#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QSize>
#include <QStackedLayout>
#include <QString>
#include <QTimer>
#include <QWidget>

#include <functional>
#include <optional>
#include <utility>

namespace washi::note_widgets {

std::pair<QIcon, QSize> iconWithTextGap(const QIcon &icon, int size, int gap = 6);

class DeleteButton : public QPushButton {
    Q_OBJECT
public:
    explicit DeleteButton(QWidget *parent = nullptr);

    bool isArmed() const noexcept { return m_armed; }

signals:
    void confirmed();

private slots:
    void onClicked();
    void disarm();

private:
    void arm();
    void applyIdleStyle();
    void applyArmedStyle();

    QIcon m_idleIcon;
    QIcon m_armedIcon;
    bool m_armed = false;
    QTimer *m_disarmTimer = nullptr;
};

class ColorPaletteBar : public QWidget {
    Q_OBJECT
public:
    explicit ColorPaletteBar(
        const QString &currentTheme,
        double cornerRadius = config::kCornerRadiusPx,
        QWidget *parent = nullptr);

    void setCurrentTheme(const QString &theme);

signals:
    void themeSelected(const QString &theme);

protected:
    void paintEvent(QPaintEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;

private:
    int indexAt(double x) const;

    QString m_currentTheme;
    double m_cornerRadius = config::kCornerRadiusPx;
    int m_hoveredIdx = -1;
};

class OptionsToggleButton : public QPushButton {
    Q_OBJECT
public:
    explicit OptionsToggleButton(
        const QString &label,
        const QIcon &icon,
        int iconPx,
        bool checked = false,
        QWidget *parent = nullptr);

protected:
    void paintEvent(QPaintEvent *event) override;
};

class OptionsPanel : public QWidget {
    Q_OBJECT
public:
    explicit OptionsPanel(
        const QString &currentTheme,
        const QString &isDecorated = QString::fromLatin1(config::kDefaultDecorator),
        QWidget *parent = nullptr,
        bool keepOnDesktop = false,
        bool showKeepOnDesktop = true);

    ColorPaletteBar *paletteBar() const noexcept { return m_paletteBar; }
    QPushButton *notesListBtn() const noexcept { return m_notesListBtn; }
    DeleteButton *deleteBtn() const noexcept { return m_deleteBtn; }
    OptionsToggleButton *keepOnDesktopBtn() const noexcept { return m_keepOnDesktopBtn; }
    QPushButton *decoratorBtn() const noexcept { return m_decoratorBtn; }
    widgets::RoundedHairlineOverlay *borderOverlay() const noexcept { return m_borderOverlay; }

    void setDecoratorType(const QString &decoratorType);
    const QString &decoratorType() const noexcept { return m_decoratorType; }
    QString cycleDecorator();

signals:
    void themeSelected(const QString &theme);
    void deleteRequested();
    void notesListRequested();
    void keepOnDesktopToggled(bool enabled);
    void decoratorPickerRequested();
    void decoratorChanged(const QString &decoratorType);
    void decoratorToggled(bool enabled);
    void dismissed(washi::note_widgets::OptionsPanel *self);

protected:
    void paintEvent(QPaintEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    void setupUi();

    bool m_dismissed = false;
    QString m_currentTheme;
    QString m_decoratorType;
    bool m_keepOnDesktop = false;
    bool m_showKeepOnDesktop = true;
    ColorPaletteBar *m_paletteBar = nullptr;
    QPushButton *m_notesListBtn = nullptr;
    DeleteButton *m_deleteBtn = nullptr;
    OptionsToggleButton *m_keepOnDesktopBtn = nullptr;
    QPushButton *m_decoratorBtn = nullptr;
    widgets::RoundedHairlineOverlay *m_borderOverlay = nullptr;
};

class EditableTitleLabel : public QWidget {
    Q_OBJECT
public:
    explicit EditableTitleLabel(
        QWidget *parent = nullptr,
        bool subtle = false,
        bool lazyEdit = false);

    void setText(const QString &text);
    const QString &currentText() const noexcept { return m_currentText; }

    void setEditable(bool editable);
    bool isEditable() const noexcept { return m_editable; }

    bool isEditing() const;
    bool startEditing();
    void commitEdit();

    bool isSubtle() const noexcept { return m_isSubtle; }
    void setSubtle(bool subtle);

    void applyTextStyle(
        const QString &textColor,
        const QString &hoverOverlay,
        bool isDarkTheme = false);

    QLabel *labelWidget() const noexcept { return m_label; }
    QLineEdit *editWidgetIfCreated() const noexcept { return m_editWidget; }
    QLineEdit *ensureEdit();

    void setOnEditCreated(std::function<void(QWidget *)> cb) {
        m_onEditCreated = std::move(cb);
    }

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

signals:
    void committed(const QString &text);
    void focusBodyRequested();

protected:
    bool eventFilter(QObject *obj, QEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private slots:
    void onEditingFinished();

private:
    void refreshTextQss();
    void applyPillStyle();
    void enterEditMode();
    void cancelEdit();
    void updateDisplay();

    bool m_editable = true;
    bool m_isSubtle = false;
    bool m_isDarkTheme = false;
    QString m_currentText;
    QString m_textColor = QStringLiteral("#555555");
    QString m_hoverOverlay = QStringLiteral("rgba(0, 0, 0, 0.12)");
    std::optional<QString> m_lastLabelQss;
    std::optional<QString> m_lastEditQss;
    std::optional<QString> m_pendingEditQss;
    std::optional<QString> m_lastPillQss;
    QStackedLayout *m_stack = nullptr;
    QLabel *m_label = nullptr;
    QLineEdit *m_editWidget = nullptr;
    std::function<void(QWidget *)> m_onEditCreated;
};

class DragHandle : public QWidget {
    Q_OBJECT
public:
    explicit DragHandle(
        QWidget *parent = nullptr,
        bool subtle = false,
        bool lazyEdit = false);

    EditableTitleLabel *titleWidget() const noexcept { return m_titleWidget; }
    void applyBg(const QString & = {}) {}

signals:
    void collapseRequested();

protected:
    void mouseDoubleClickEvent(QMouseEvent *event) override;

private:
    EditableTitleLabel *m_titleWidget = nullptr;
    QWidget *m_dragArea = nullptr;
};

class TitleBar : public QWidget {
    Q_OBJECT
public:
    explicit TitleBar(
        QWidget *parent = nullptr,
        bool deferTheme = false,
        bool focused = true,
        bool lazyControls = false);

    bool controlsBuilt() const noexcept { return m_controlsBuilt; }
    void ensureControls(bool deferTheme = false);

    DragHandle *dragHandle() const noexcept { return m_dragHandle; }
    widgets::FloatingButton *addBtn();
    widgets::FloatingButton *pinBtn();
    widgets::FloatingButton *optsBtn();
    widgets::FloatingButton *closeBtn();

    void setOnControlsBuilt(std::function<void(const QList<QWidget *> &)> cb) {
        m_onControlsBuilt = std::move(cb);
    }

    void setPinned(bool pinned);
    void setAutoCollapseHint(bool enabled);
    void applyColors(
        const QString &titleBg,
        const QString &btnColor,
        const QString &hoverOverlay,
        bool isDarkTheme,
        const QString &noteBg = {});

    void setControlsVisible(bool visible);
    void setCompact(bool compact);
    bool isCompact() const noexcept { return m_compact; }
    void setFocused(bool focused);
    void setTitleText(const QString &text);
    void setTitleEditable(bool editable);
    bool startTitleEdit();

signals:
    void newNoteRequested();
    void optionsRequested();
    void closeRequested();
    void titleCommitted(const QString &title);
    void focusBodyRequested();
    void pinToggled(bool pinned);
    void collapseRequested();

private slots:
    void refreshPinIcon();

private:
    void setupUi(bool deferTheme, bool lazyControls);
    void applyControlsTheme(const QString &btnColor, bool isDarkTheme);
    void applyVisibility();
    void rebuildBarStyle();

    QString m_titleBg = QStringLiteral("#F9E44A");
    QString m_noteBg = QStringLiteral("#FFF176");
    QString m_btnColor = QStringLiteral("#1a1a1a");
    bool m_isDarkTheme = false;
    bool m_isFocused = true;
    bool m_compact = false;
    std::optional<QString> m_lastBarQss;
    bool m_controlsBuilt = false;
    bool m_pinnedState = false;
    bool m_autoCollapseHintEnabled = false;
    std::optional<std::pair<QString, bool>> m_pendingBtnTheme;
    std::optional<std::pair<QString, bool>> m_lastControlsTheme;
    DragHandle *m_dragHandle = nullptr;
    widgets::FloatingButton *m_addBtn = nullptr;
    widgets::FloatingButton *m_pinBtn = nullptr;
    widgets::FloatingButton *m_optsBtn = nullptr;
    widgets::FloatingButton *m_closeBtn = nullptr;
    std::function<void(const QList<QWidget *> &)> m_onControlsBuilt;
};

class FindBar : public QWidget {
    Q_OBJECT
public:
    static constexpr int kBarHeight = 34;
    static constexpr int kButtonSize = 24;
    static constexpr int kIconPx = 14;

    explicit FindBar(QWidget *parent = nullptr);

    QLineEdit *input() const noexcept { return m_input; }
    QLabel *countLabel() const noexcept { return m_countLabel; }
    widgets::FloatingButton *prevBtn() const noexcept { return m_prevBtn; }
    widgets::FloatingButton *nextBtn() const noexcept { return m_nextBtn; }
    widgets::FloatingButton *closeBtn() const noexcept { return m_closeBtn; }

    QString query() const;
    void setQuery(const QString &text);
    void focusInput(bool selectAll = true);
    void setMatchStatus(int current, int total, bool hasQuery);
    void applyColors(
        const QString &bgColor,
        const QString &textColor,
        const QString &btnColor,
        bool isDarkTheme,
        const QString &separatorColor = {});

signals:
    void queryChanged(const QString &text);
    void findNextRequested();
    void findPreviousRequested();
    void closeRequested();

protected:
    bool eventFilter(QObject *obj, QEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    void setupUi();
    void refreshCountStyle();

    QString m_bgColor = QStringLiteral("#FFF176");
    QString m_textColor = QStringLiteral("#1a1a1a");
    QString m_btnColor = QStringLiteral("#555555");
    QString m_separatorColor = QStringLiteral("#FCEB60");
    bool m_isDarkTheme = false;
    bool m_noMatches = false;
    QLineEdit *m_input = nullptr;
    QLabel *m_countLabel = nullptr;
    widgets::FloatingButton *m_prevBtn = nullptr;
    widgets::FloatingButton *m_nextBtn = nullptr;
    widgets::FloatingButton *m_closeBtn = nullptr;
};

class FormatBar : public QWidget {
    Q_OBJECT
public:
    static constexpr int kTotalSlots = 8;
    static constexpr int kDefaultBarWidth = 396;
    static constexpr int kDefaultBtnWidth = 40;
    static constexpr int kDefaultBarHeight = 36;
    static constexpr int kDefaultGap = 9;
    static constexpr int kDefaultLeftMargin = 8;
    static constexpr int kMinBtnWidth = 20;
    static constexpr int kIconPx = 18;

    explicit FormatBar(
        QWidget *parent = nullptr,
        bool deferTheme = false,
        bool lazyUi = false);

    bool buttonsBuilt() const noexcept { return m_buttonsBuilt; }
    void ensureButtons(bool deferTheme = false);

    widgets::FloatingButton *boldBtn();
    widgets::FloatingButton *italicBtn();
    widgets::FloatingButton *underlineBtn();
    widgets::FloatingButton *strikeBtn();
    widgets::FloatingButton *bulletBtn();
    widgets::FloatingButton *numberedBtn();
    widgets::FloatingButton *checklistBtn();

    void setOnButtonsBuilt(std::function<void(const QList<widgets::FloatingButton *> &)> cb) {
        m_onButtonsBuilt = std::move(cb);
    }

    void applySize(int widthOrSize);
    void applyColors(
        const QString &bgColor,
        const QString &btnColor,
        bool isDarkTheme,
        const QString &separatorColor = {},
        const QString &activeColor = {},
        const QString &topBarColor = {});

    QSize sizeHint() const override;

public slots:
    void setVisible(bool visible) override;

signals:
    void boldClicked();
    void italicClicked();
    void underlineClicked();
    void strikeClicked();
    void bulletClicked();
    void numberedClicked();
    void checklistClicked();

protected:
    void showEvent(QShowEvent *event) override;

private:
    struct ColorTuple {
        QString bgColor;
        QString btnColor;
        bool isDarkTheme = false;
        QString sep;
        QString active;
        bool operator==(const ColorTuple &other) const noexcept = default;
    };

    void setupUi(bool deferTheme);
    QList<widgets::FloatingButton *> buttons() const;
    static widgets::FloatingButton *makeBtn(
        const QString &label,
        const QString &name,
        const QString &extraCss,
        const QString &tooltip,
        const QString &shortcutKey,
        const QString &hint,
        bool deferStyle);
    void applyColorsNow(const ColorTuple &colors);

    int m_btnW = kDefaultBtnWidth;
    bool m_buttonsBuilt = false;
    std::optional<ColorTuple> m_pendingColors;
    std::optional<ColorTuple> m_lastAppliedColors;
    std::optional<int> m_pendingBtnW;
    widgets::FloatingButton *m_boldBtn = nullptr;
    widgets::FloatingButton *m_italicBtn = nullptr;
    widgets::FloatingButton *m_underlineBtn = nullptr;
    widgets::FloatingButton *m_strikeBtn = nullptr;
    widgets::FloatingButton *m_bulletBtn = nullptr;
    widgets::FloatingButton *m_numberedBtn = nullptr;
    widgets::FloatingButton *m_checklistBtn = nullptr;
    std::function<void(const QList<widgets::FloatingButton *> &)> m_onButtonsBuilt;
};

class OverlayScrollBar : public QScrollBar {
    Q_OBJECT
public:
    explicit OverlayScrollBar(
        QWidget *target,
        QWidget *parent = nullptr,
        bool deferTheme = false);

    void applyColors(const QString &thumb, const QString &hover, const QString &pressed);

protected:
    bool eventFilter(QObject *obj, QEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;

private slots:
    void hideIfIdle();
    void restartHideTimer();
    void onSourceValue(int value);
    void onSourceRange(int minimum, int maximum);
    void onOverlayValue(int value);

private:
    struct StyleKey {
        QString thumb;
        QString hover;
        QString pressed;
        int width = 0;
        bool operator==(const StyleKey &other) const noexcept = default;
    };

    void applyStyle();
    void reposition();
    bool hasRange() const;
    void reveal();

    QWidget *m_target = nullptr;
    QScrollBar *m_source = nullptr;
    QString m_thumb = QStringLiteral("rgba(0, 0, 0, 0.18)");
    QString m_thumbHover = QStringLiteral("rgba(0, 0, 0, 0.30)");
    QString m_thumbPressed = QStringLiteral("rgba(0, 0, 0, 0.40)");
    std::optional<StyleKey> m_lastStyleKey;
    QTimer *m_hideTimer = nullptr;
};

}  // namespace washi::note_widgets
