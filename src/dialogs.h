#pragma once

#include "theme.h"

#include <QCheckBox>
#include <QColor>
#include <QDialog>
#include <QFont>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPoint>
#include <QPushButton>
#include <QRectF>
#include <QScrollArea>
#include <QSize>
#include <QStackedWidget>
#include <QString>
#include <QTimer>
#include <QToolButton>
#include <QWidget>

#include <map>
#include <optional>

namespace washi {

class MailtoLink : public theme::ThemedLabel {
    Q_OBJECT
public:
    explicit MailtoLink(const QString &email, QWidget *parent = nullptr);

signals:
    void clicked();

protected:
    void mouseReleaseEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
};

class BookmarkTab : public QPushButton {
    Q_OBJECT
public:
    static constexpr int kHeight = 48;
    static constexpr int kStickerWidth = 176;
    static constexpr int kCardEdge = 190;
    static constexpr int kOverlap = 8;
    static constexpr double kRadius = 12.0;
    static constexpr int kTextInset = 14;
    static constexpr int kIconPx = 16;
    static constexpr int kIconGap = 8;
    static constexpr double kShadowHeight = 3.0;

    explicit BookmarkTab(
        const QString &text, const QString &iconName = {}, QWidget *parent = nullptr);

    QSize sizeHint() const override;

protected:
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

private:
    QPainterPath stickerPath() const;
    QString m_iconName;
};

class ChromeTitleBar : public QWidget {
    Q_OBJECT
public:
    explicit ChromeTitleBar(const QString &title, QWidget *parent = nullptr);

    void setTitle(const QString &title);
    const QString &title() const { return m_titleText; }
    QPushButton *closeButton() const noexcept { return m_closeBtn; }

protected:
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

private:
    QString m_titleText;
    QLabel *m_titleLabel = nullptr;
    QPushButton *m_closeBtn = nullptr;
    bool m_dragging = false;
    QPoint m_dragOffset;
};

class ChromeDialog : public QDialog {
    Q_OBJECT
public:
    explicit ChromeDialog(const QString &title, QWidget *parent = nullptr);

    ChromeTitleBar *chromeHeader() const noexcept { return m_chromeHeader; }

protected:
    void paintEvent(QPaintEvent *event) override;
    void showEvent(QShowEvent *event) override;

private:
    void centerOnScreen();

    ChromeTitleBar *m_chromeHeader = nullptr;
    bool m_centered = false;
};

class PrefsCheckBox : public QCheckBox {
    Q_OBJECT
public:
    static constexpr int kBoxSize = 18;
    static constexpr int kBoxLeft = 4;
    static constexpr int kTextGap = 16;
    static constexpr int kRowHeight = 28;
    static constexpr int kTextIndent = kBoxLeft + kBoxSize + kTextGap;
    static constexpr int kTickSize = 14;

    explicit PrefsCheckBox(
        const QString &text,
        QWidget *parent = nullptr,
        bool indicatorOnRight = false);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;
    QRectF indicatorRect() const;

protected:
    bool hitButton(const QPoint &pos) const override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

private:
    bool m_indicatorOnRight = false;
};

class NoteSizeCounter : public QWidget {
    Q_OBJECT
public:
    static constexpr int kHeight = PrefsCheckBox::kBoxSize;
    static constexpr int kFocusGutter = 2;
    static constexpr int kStepWidth = PrefsCheckBox::kBoxSize;
    static constexpr int kValueWidth = 40;
    static constexpr double kGlyphPx = 7.0;
    static constexpr double kRadius = PrefsCheckBox::kBoxSize / 4.0;

    explicit NoteSizeCounter(
        int minimum, int maximum, int value, QWidget *parent = nullptr);

    int minimum() const noexcept { return m_minimum; }
    int maximum() const noexcept { return m_maximum; }
    int value() const noexcept { return m_value; }
    void setValue(int value);

    QToolButton *decrementButton() const noexcept { return m_decrementBtn; }
    QToolButton *incrementButton() const noexcept { return m_incrementBtn; }
    QLabel *valueLabel() const noexcept { return m_valueLabel; }

signals:
    void valueChanged(int value);

protected:
    bool eventFilter(QObject *obj, QEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;

private:
    QToolButton *makeButton(const QString &objectName, const QString &tooltip);
    void step(int delta);
    void syncUi();
    QRectF bodyRect() const;
    QRectF readoutRect() const;
    QColor buttonFill(const QToolButton *btn) const;
    void paintGlyph(QPainter &painter, const QToolButton *btn, bool plus) const;
    QPainterPath endCellOutline(const QRectF &outer, bool leftSide, double radius) const;

    int m_minimum = 8;
    int m_maximum = 24;
    int m_value = 12;
    QToolButton *m_decrementBtn = nullptr;
    QLabel *m_valueLabel = nullptr;
    QToolButton *m_incrementBtn = nullptr;
};

class SettingsPage : public QWidget {
    Q_OBJECT
public:
    explicit SettingsPage(
        std::optional<bool> trayAvailable = std::nullopt,
        std::optional<bool> xcbAvailable = std::nullopt,
        QWidget *parent = nullptr);

    PrefsCheckBox *autostartCheckBox() const noexcept { return m_autostartCb; }
    PrefsCheckBox *hideDockCheckBox() const noexcept { return m_hideDockCb; }
    PrefsCheckBox *autoCollapseCheckBox() const noexcept { return m_autoCollapseCb; }
    PrefsCheckBox *autoDeleteEmptyCheckBox() const noexcept { return m_autoDeleteEmptyCb; }
    NoteSizeCounter *noteSizeCounter() const noexcept { return m_noteSizeCounter; }
    theme::ThemedLabel *statusLabel() const noexcept { return m_statusLabel; }

signals:
    void hideFromDockChanged(bool hidden);
    void autoCollapseChanged(bool enabled);
    void noteFontSizeChanged(int pointSize);

private slots:
    void onNoteFontSizeChanged(int pointSize);
    void onHideDockToggled(bool checked);
    void onAutoCollapseToggled(bool checked);
    void onAutoDeleteEmptyToggled(bool checked);
    void onAutostartToggled(bool checked);

private:
    QLabel *makeSettingIcon(const QString &name);
    void disableHideDock(const QString &reason);
    void disableAutoCollapse(const QString &reason);

    QLabel *m_hideDockIcon = nullptr;
    PrefsCheckBox *m_autostartCb = nullptr;
    PrefsCheckBox *m_hideDockCb = nullptr;
    theme::ThemedLabel *m_hideDockNote = nullptr;
    QLabel *m_autoCollapseIcon = nullptr;
    PrefsCheckBox *m_autoCollapseCb = nullptr;
    theme::ThemedLabel *m_autoCollapseNote = nullptr;
    PrefsCheckBox *m_autoDeleteEmptyCb = nullptr;
    NoteSizeCounter *m_noteSizeCounter = nullptr;
    theme::ThemedLabel *m_statusLabel = nullptr;
};

class ShortcutsPage : public QWidget {
    Q_OBJECT
public:
    explicit ShortcutsPage(QWidget *parent = nullptr);

    const QList<QLabel *> &keycapLabels() const noexcept { return m_keycapLabels; }

private:
    QList<QLabel *> m_keycapLabels;
};

class AboutPage : public QWidget {
    Q_OBJECT
public:
    explicit AboutPage(QWidget *parent = nullptr);

    MailtoLink *contactLink() const noexcept { return m_contactLink; }
    theme::ThemedLabel *contactStatusLabel() const noexcept { return m_contactStatus; }
    QLabel *versionLabel() const noexcept { return m_versionLabel; }
    QLabel *builtWithLabel() const noexcept { return m_builtWithLabel; }

private slots:
    void openContactEmail();
    void hideContactStatus();

private:
    QLabel *m_versionLabel = nullptr;
    QLabel *m_builtWithLabel = nullptr;
    MailtoLink *m_contactLink = nullptr;
    theme::ThemedLabel *m_contactStatus = nullptr;
    QTimer *m_contactStatusTimer = nullptr;
};

class PreferencesWindow : public ChromeDialog {
    Q_OBJECT
public:
    explicit PreferencesWindow(
        std::optional<bool> trayAvailable = std::nullopt,
        std::optional<bool> xcbAvailable = std::nullopt,
        QWidget *parent = nullptr);

    QString currentPage() const;
    void showPage(const QString &key);

    SettingsPage *settingsPage() const noexcept { return m_settingsPage; }
    ShortcutsPage *shortcutsPage() const noexcept { return m_shortcutsPage; }
    AboutPage *aboutPage() const noexcept { return m_aboutPage; }
    QPushButton *closeButton() const noexcept { return m_closeBtn; }

signals:
    void hideFromDockChanged(bool hidden);
    void autoCollapseChanged(bool enabled);
    void noteFontSizeChanged(int pointSize);

private:
    void fitToScreen();

    QStackedWidget *m_stack = nullptr;
    std::map<QString, BookmarkTab *> m_navButtons;
    std::map<QString, class PageScroll *> m_pages;
    SettingsPage *m_settingsPage = nullptr;
    ShortcutsPage *m_shortcutsPage = nullptr;
    AboutPage *m_aboutPage = nullptr;
    QPushButton *m_closeBtn = nullptr;
};

}  // namespace washi
