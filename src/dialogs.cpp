#include "dialogs.h"

#include "app_identity.h"
#include "autostart.h"
#include "config.h"
#include "focus_ring.h"
#include "theme.h"
#include "utils.h"
#include "version.h"
#include "widgets.h"

#include <QApplication>
#include <QButtonGroup>
#include <QClipboard>
#include <QColor>
#include <QCursor>
#include <QDesktopServices>
#include <QEnterEvent>
#include <QEvent>
#include <QFocusEvent>
#include <QFrame>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLayout>
#include <QLineF>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QPen>
#include <QRectF>
#include <QScrollBar>
#include <QShowEvent>
#include <QSizePolicy>
#include <QSpacerItem>
#include <QSystemTrayIcon>
#include <QUrl>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <QWindow>

#include <algorithm>
#include <array>
#include <cmath>
#include <exception>
#include <stdexcept>

namespace washi {

namespace {

constexpr int kShellGap = 20;
constexpr int kChromeIconPx = 16;

constexpr const char *kCloseQss =
    "QPushButton#prefsCloseButton {"
    "  background-color: #262626;"
    "  border: 1px solid #4a4a4a;"
    "  border-radius: 8px;"
    "  color: #f2f2f2;"
    "  padding: 0px 18px;"
    "  outline: none;"
    "}"
    "QPushButton#prefsCloseButton[washiKeyboardFocus=\"true\"]:focus {"
    "  border-color: #4CAF50;"
    "}"
    "QPushButton#prefsCloseButton:hover {"
    "  background-color: #2e2e2e;"
    "  border-color: #5a5a5a;"
    "}"
    "QPushButton#prefsCloseButton[washiKeyboardFocus=\"true\"]:focus:hover {"
    "  border-color: #66BB6A;"
    "}"
    "QPushButton#prefsCloseButton:pressed {"
    "  background-color: #202020;"
    "  border-color: #3c3c3c;"
    "}";

constexpr const char *kScrollbarQss =
    "QScrollBar#prefsScrollBar:vertical {"
    "  background: transparent;"
    "  width: 5px;"
    "  margin: 2px 0px;"
    "}"
    "QScrollBar#prefsScrollBar::handle:vertical {"
    "  background: #555555;"
    "  min-height: 28px;"
    "  border-radius: 2px;"
    "}"
    "QScrollBar#prefsScrollBar::handle:vertical:hover {"
    "  background: #777777;"
    "}"
    "QScrollBar#prefsScrollBar::add-line:vertical,"
    "QScrollBar#prefsScrollBar::sub-line:vertical {"
    "  height: 0px;"
    "}"
    "QScrollBar#prefsScrollBar::add-page:vertical,"
    "QScrollBar#prefsScrollBar::sub-page:vertical {"
    "  background: transparent;"
    "}";

void applyFont(QWidget *widget, double sizePt, bool bold = false) {
    QFont font(widget->font());
    font.setPointSizeF(sizePt);
    if (bold) {
        font.setWeight(QFont::DemiBold);
    }
    widget->setFont(font);
}

class CardOverlay : public QWidget {
public:
    explicit CardOverlay(QWidget *parent = nullptr) : QWidget(parent) {
        setAttribute(Qt::WA_TransparentForMouseEvents, true);
        setAttribute(Qt::WA_TranslucentBackground, true);
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const double radius = theme::kChromeCardRadius;
        QPainterPath outer;
        outer.addRect(QRectF(rect()));
        QPainterPath inner;
        inner.addRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), radius, radius);
        painter.fillPath(outer.subtracted(inner), QColor(QLatin1String(theme::kChromeWindowColor)));
        painter.setPen(QPen(QColor(QLatin1String(theme::kChromeCardBorder)), 1.0));
        painter.setBrush(Qt::NoBrush);
        painter.drawPath(inner);
    }
};

class ContentCard : public QWidget {
public:
    explicit ContentCard(QWidget *parent = nullptr) : QWidget(parent) {
        setObjectName(QStringLiteral("prefsContentCard"));
        setAttribute(Qt::WA_TranslucentBackground, true);
        m_overlay = new CardOverlay(this);
        m_overlay->setGeometry(rect());
        m_overlay->raise();
    }

    void raiseOverlay() {
        m_overlay->setGeometry(rect());
        m_overlay->raise();
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setBrush(QColor(QLatin1String(theme::kChromeCardColor)));
        painter.setPen(QPen(QColor(QLatin1String(theme::kChromeCardBorder)), 1.0));
        const double radius = theme::kChromeCardRadius;
        painter.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), radius, radius);
    }

    void resizeEvent(QResizeEvent *event) override {
        QWidget::resizeEvent(event);
        raiseOverlay();
    }

    void showEvent(QShowEvent *event) override {
        QWidget::showEvent(event);
        raiseOverlay();
    }

private:
    CardOverlay *m_overlay = nullptr;
};

class BookmarkBody : public QWidget {
public:
    explicit BookmarkBody(QWidget *parent = nullptr) : QWidget(parent) {
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    }

    void setWidgets(QWidget *sidebar, QWidget *card, int sidebarWidth, int overlap) {
        m_sidebar = sidebar;
        m_card = card;
        m_sidebarWidth = sidebarWidth;
        m_overlap = overlap;
        layoutWidgets();
        if (m_sidebar) {
            m_sidebar->raise();
        }
    }

protected:
    void resizeEvent(QResizeEvent *event) override {
        QWidget::resizeEvent(event);
        layoutWidgets();
    }

private:
    void layoutWidgets() {
        if (!m_sidebar || !m_card) {
            return;
        }
        m_card->setGeometry(
            m_sidebarWidth, 0, std::max(0, width() - m_sidebarWidth), height());
        m_sidebar->setGeometry(0, 0, m_sidebarWidth + m_overlap, height());
    }

    QWidget *m_sidebar = nullptr;
    QWidget *m_card = nullptr;
    int m_sidebarWidth = 0;
    int m_overlap = 0;
};

class Divider : public QWidget {
public:
    explicit Divider(QWidget *parent = nullptr) : QWidget(parent) {
        setFixedHeight(1);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.fillRect(rect(), QColor(QLatin1String(theme::kChromeDividerColor)));
    }
};

class KeycapLabel : public QLabel {
public:
    static constexpr int kHeight = 26;
    static constexpr int kHPadding = 11;
    static constexpr double kRadius = 6.0;
    static constexpr int kDepth = 3;

    KeycapLabel(const QString &text, const QFont &font, QWidget *parent = nullptr)
        : QLabel(text, parent) {
        setObjectName(QStringLiteral("shortcutKeycap"));
        setFont(font);
        setAlignment(Qt::AlignCenter);
        setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
        setFixedHeight(kHeight);
    }

    QSize sizeHint() const override {
        const int w = fontMetrics().horizontalAdvance(text()) + 2 * kHPadding;
        return QSize(w, kHeight);
    }

    QSize minimumSizeHint() const override { return sizeHint(); }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);

        const QRectF face(0.5, 0.5, width() - 1.0, height() - kDepth - 1.0);
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(0, 0, 0, 115));
        painter.drawRoundedRect(face.translated(0.0, kDepth), kRadius, kRadius);

        QLinearGradient gradient(face.topLeft(), face.bottomLeft());
        gradient.setColorAt(0.0, QColor(QStringLiteral("#4b4b4b")));
        gradient.setColorAt(0.45, QColor(QStringLiteral("#373737")));
        gradient.setColorAt(1.0, QColor(QStringLiteral("#2a2a2a")));
        painter.setBrush(gradient);
        painter.setPen(QPen(QColor(QStringLiteral("#5f5f5f")), 1.0));
        painter.drawRoundedRect(face, kRadius, kRadius);

        painter.setPen(QPen(QColor(255, 255, 255, 26), 1.0));
        painter.drawLine(QLineF(
            face.left() + kRadius,
            face.top() + 2.0,
            face.right() - kRadius,
            face.top() + 2.0));

        painter.setFont(font());
        painter.setPen(palette().color(QPalette::ButtonText));
        painter.drawText(
            face.adjusted(kHPadding, 0.0, -kHPadding, 0.0), Qt::AlignCenter, text());
    }
};

class ShortcutRow : public QWidget {
public:
    static constexpr int kRowHeight = 38;

    ShortcutRow(
        const QString &keys,
        const QString &what,
        const QFont &keycapFont,
        QWidget *parent = nullptr)
        : QWidget(parent) {
        setMinimumHeight(kRowHeight);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);

        auto *layout = new QHBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(24);

        m_description = new QLabel(what, this);
        m_description->setWordWrap(true);
        m_description->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        m_description->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        applyFont(m_description, 10.5);

        m_keycap = new KeycapLabel(keys, keycapFont, this);
        layout->addWidget(m_description, 1);
        layout->addWidget(m_keycap, 0, Qt::AlignRight | Qt::AlignVCenter);
    }

    QLabel *keycap() const noexcept { return m_keycap; }

private:
    QLabel *m_description = nullptr;
    KeycapLabel *m_keycap = nullptr;
};

}  // namespace

class PageScroll : public QScrollArea {
public:
    explicit PageScroll(QWidget *content, QWidget *parent = nullptr)
        : QScrollArea(parent), m_content(content) {
        setObjectName(QStringLiteral("prefsScroll"));
        setWidget(content);
        setWidgetResizable(true);
        setFrameShape(QFrame::NoFrame);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        viewport()->setAutoFillBackground(false);
        verticalScrollBar()->setObjectName(QStringLiteral("prefsScrollBar"));
        verticalScrollBar()->setStyleSheet(QLatin1String(kScrollbarQss));

        const QString cardWindow = QLatin1String(theme::kChromeCardColor);
        theme::pinPalette(this, cardWindow);
        theme::pinPalette(viewport(), cardWindow);
        theme::pinPalette(content, cardWindow);
    }

    void reserveContentHeight() {
        QLayout *lay = m_content ? m_content->layout() : nullptr;
        if (!lay || width() <= 0) {
            return;
        }
        const int sbW = verticalScrollBar()->sizeHint().width();
        const int viewportWidth = std::max(1, width() - sbW - 2);
        const int h = lay->totalHeightForWidth(viewportWidth);
        if (h >= 0 && m_content->minimumHeight() != h) {
            m_content->setMinimumHeight(h);
        }
    }

protected:
    void showEvent(QShowEvent *event) override {
        QScrollArea::showEvent(event);
        reserveContentHeight();
    }

    void resizeEvent(QResizeEvent *event) override {
        QScrollArea::resizeEvent(event);
        reserveContentHeight();
    }

private:
    QWidget *m_content = nullptr;
};

// ---- MailtoLink ----

MailtoLink::MailtoLink(const QString &email, QWidget *parent)
    : theme::ThemedLabel(email, Role::Link, 9.5, false, parent) {
    setTextFormat(Qt::PlainText);
    QFont f(font());
    f.setUnderline(true);
    setFont(f);
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::StrongFocus);
}

void MailtoLink::mouseReleaseEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton && rect().contains(event->position().toPoint())) {
        emit clicked();
        event->accept();
        return;
    }
    theme::ThemedLabel::mouseReleaseEvent(event);
}

void MailtoLink::keyPressEvent(QKeyEvent *event) {
    const int k = event->key();
    if (k == Qt::Key_Return || k == Qt::Key_Enter || k == Qt::Key_Space) {
        emit clicked();
        event->accept();
        return;
    }
    theme::ThemedLabel::keyPressEvent(event);
}

// ---- BookmarkTab ----

BookmarkTab::BookmarkTab(const QString &text, const QString &iconName, QWidget *parent)
    : QPushButton(text, parent), m_iconName(iconName) {
    setCheckable(true);
    setFixedHeight(kHeight);
    setMinimumWidth(kCardEdge + kOverlap);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setCursor(Qt::PointingHandCursor);
    setAttribute(Qt::WA_Hover, true);
    applyFont(this, 10.0);
}

QSize BookmarkTab::sizeHint() const {
    return QSize(kCardEdge + kOverlap, kHeight);
}

void BookmarkTab::enterEvent(QEnterEvent *event) {
    QPushButton::enterEvent(event);
    update();
}

void BookmarkTab::leaveEvent(QEvent *event) {
    QPushButton::leaveEvent(event);
    update();
}

QPainterPath BookmarkTab::stickerPath() const {
    QPainterPath path;
    constexpr double left = 0.5;
    constexpr double top = 0.5;
    const double bottom = height() - kShadowHeight - 0.5;
    constexpr double r = kRadius;
    const bool selected = isChecked();
    const double right = selected ? static_cast<double>(width()) : static_cast<double>(kStickerWidth) - 0.5;

    path.moveTo(left + r, top);
    if (selected) {
        path.lineTo(right, top);
        path.lineTo(right, bottom);
        path.lineTo(left + r, bottom);
    } else {
        path.lineTo(right - r, top);
        path.arcTo(QRectF(right - 2.0 * r, top, 2.0 * r, 2.0 * r), 90.0, -90.0);
        path.lineTo(right, bottom - r);
        path.arcTo(QRectF(right - 2.0 * r, bottom - 2.0 * r, 2.0 * r, 2.0 * r), 0.0, -90.0);
        path.lineTo(left + r, bottom);
    }
    path.arcTo(QRectF(left, bottom - 2.0 * r, 2.0 * r, 2.0 * r), 270.0, -90.0);
    path.lineTo(left, top + r);
    path.arcTo(QRectF(left, top, 2.0 * r, 2.0 * r), 180.0, -90.0);
    path.closeSubpath();
    return path;
}

void BookmarkTab::paintEvent(QPaintEvent *) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);

    const bool selected = isChecked();
    const bool enabled = isEnabled();
    const bool hovered = underMouse() && enabled;
    const QPainterPath path = stickerPath();

    painter.save();
    painter.setClipRect(QRectF(0.0, 0.0, kStickerWidth, height()));
    painter.translate(0.0, 2.0);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(QStringLiteral("#0f0f0f")));
    painter.drawPath(path);
    painter.restore();

    QColor fill;
    if (selected) {
        fill = QColor(QLatin1String(theme::kChromeCardColor));
    } else if (hovered) {
        fill = QColor(QStringLiteral("#262626"));
    } else if (enabled) {
        fill = QColor(QStringLiteral("#1f1f1f"));
    } else {
        fill = QColor(QStringLiteral("#1a1a1a"));
    }

    painter.setPen(Qt::NoPen);
    painter.setBrush(fill);
    painter.drawPath(path);

    QColor border;
    if (selected) {
        border = QColor(QStringLiteral("#484848"));
    } else if (hovered) {
        border = QColor(QStringLiteral("#505050"));
    } else if (enabled) {
        border = QColor(QStringLiteral("#3a3a3a"));
    } else {
        border = QColor(QStringLiteral("#2b2b2b"));
    }
    const int borderRight = selected ? kCardEdge : kStickerWidth;
    painter.save();
    painter.setClipRect(QRectF(0.0, 0.0, borderRight, height()));
    painter.setPen(QPen(border, 1.0));
    painter.setBrush(Qt::NoBrush);
    painter.drawPath(path);
    painter.restore();

    QColor textColor;
    if (selected) {
        textColor = QColor(QStringLiteral("#f5f5f5"));
    } else if (hovered) {
        textColor = QColor(QStringLiteral("#d8d8d8"));
    } else if (enabled) {
        textColor = QColor(QStringLiteral("#8f8f8f"));
    } else {
        textColor = palette().color(QPalette::Disabled, QPalette::WindowText);
    }

    painter.setPen(textColor);
    painter.setFont(font());
    painter.save();
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    painter.setClipRect(QRectF(0.0, 0.0, kStickerWidth, height()));
    int textLeft = kTextInset;
    if (!m_iconName.isEmpty()) {
        const QPixmap icon =
            utils::iconPixmap(m_iconName, textColor.name(), kIconPx, 0.0, devicePixelRatioF());
        const double iconY = (height() - kShadowHeight - kIconPx) / 2.0;
        painter.drawPixmap(kTextInset, static_cast<int>(std::llround(iconY)), icon);
        textLeft += kIconPx + kIconGap;
    }
    painter.drawText(
        QRectF(
            textLeft,
            0.0,
            kStickerWidth - textLeft - kTextInset,
            height() - kShadowHeight),
        Qt::AlignLeft | Qt::AlignVCenter,
        text());
    painter.restore();
}

// ---- ChromeTitleBar ----

ChromeTitleBar::ChromeTitleBar(const QString &title, QWidget *parent)
    : QWidget(parent), m_titleText(title) {
    constexpr int kCloseSize = 22;
    constexpr int kTopInset = kShellGap;
    constexpr int kBarHeight = kTopInset + kCloseSize;
    constexpr int kSideInset = kShellGap;

    setObjectName(QStringLiteral("chromeTitleBar"));
    setCursor(Qt::SizeAllCursor);
    setToolTip(QStringLiteral("Click and drag to move this window"));
    setFixedHeight(kBarHeight);

    auto *layout = new QGridLayout(this);
    layout->setContentsMargins(kSideInset, kTopInset, kSideInset, 0);
    layout->setSpacing(0);
    layout->addItem(
        new QSpacerItem(kCloseSize, 0, QSizePolicy::Fixed, QSizePolicy::Fixed), 0, 0);

    m_titleLabel = new QLabel(title, this);
    m_titleLabel->setObjectName(QStringLiteral("chromeTitleLabel"));
    m_titleLabel->setForegroundRole(QPalette::WindowText);
    m_titleLabel->setAlignment(Qt::AlignCenter);
    m_titleLabel->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    applyFont(m_titleLabel, 10.5, true);
    layout->addWidget(m_titleLabel, 0, 1, Qt::AlignCenter);
    layout->setColumnStretch(1, 1);

    m_closeBtn = new QPushButton(this);
    m_closeBtn->setObjectName(QStringLiteral("chromeCloseButton"));
    m_closeBtn->setFixedSize(kCloseSize, kCloseSize);
    m_closeBtn->setIcon(utils::createCloseIcon(QStringLiteral("#bdbdbd"), 12));
    m_closeBtn->setIconSize(QSize(12, 12));
    m_closeBtn->setCursor(Qt::PointingHandCursor);
    m_closeBtn->setToolTip(QStringLiteral("Close (Esc)"));
    m_closeBtn->setStyleSheet(
        QStringLiteral(
            "QPushButton#chromeCloseButton {"
            "  background-color: #232323;"
            "  border: 1px solid #3d3d3d;"
            "  border-radius: 11px;"
            "  outline: none;"
            "}"
            "QPushButton#chromeCloseButton[%1=\"true\"]:focus {"
            "  border-color: %2;"
            "}"
            "QPushButton#chromeCloseButton:hover {"
            "  background-color: #383838;"
            "  border-color: #555555;"
            "}"
            "QPushButton#chromeCloseButton[%1=\"true\"]:focus:hover {"
            "  border-color: %3;"
            "}")
            .arg(
                QLatin1String(focus_ring::kKeyboardFocusProperty),
                QLatin1String(theme::kFocusRingColor),
                QLatin1String(theme::kFocusRingHoverColor)));
    connect(m_closeBtn, &QPushButton::clicked, this, [this]() {
        if (QWidget *w = window()) {
            w->close();
        }
    });
    layout->addWidget(m_closeBtn, 0, 2, Qt::AlignVCenter);
}

void ChromeTitleBar::setTitle(const QString &title) {
    m_titleText = title;
    m_titleLabel->setText(title);
}

void ChromeTitleBar::mousePressEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton) {
        if (QWidget *w = window()) {
            if (QWindow *wh = w->windowHandle(); wh && wh->startSystemMove()) {
                event->accept();
                return;
            }
            m_dragging = true;
            m_dragOffset = event->globalPosition().toPoint() - w->pos();
            event->accept();
            return;
        }
    }
    QWidget::mousePressEvent(event);
}

void ChromeTitleBar::mouseMoveEvent(QMouseEvent *event) {
    if (m_dragging) {
        if (QWidget *w = window()) {
            w->move(event->globalPosition().toPoint() - m_dragOffset);
            event->accept();
            return;
        }
    }
    QWidget::mouseMoveEvent(event);
}

void ChromeTitleBar::mouseReleaseEvent(QMouseEvent *event) {
    if (m_dragging) {
        m_dragging = false;
        event->accept();
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

// ---- ChromeDialog ----

ChromeDialog::ChromeDialog(const QString &title, QWidget *parent)
    : QDialog(parent, Qt::Dialog | Qt::FramelessWindowHint) {
    setWindowTitle(title);
    setAttribute(Qt::WA_TranslucentBackground, true);
    theme::pinPalette(this);
    m_chromeHeader = new ChromeTitleBar(title, this);
}

void ChromeDialog::paintEvent(QPaintEvent *) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setBrush(QColor(QLatin1String(theme::kChromeWindowColor)));
    painter.setPen(QPen(QColor(QLatin1String(theme::kChromeWindowBorder)), 1.0));
    painter.drawRoundedRect(
        QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5),
        theme::kChromePanelRadius,
        theme::kChromePanelRadius);
}

void ChromeDialog::showEvent(QShowEvent *event) {
    QDialog::showEvent(event);
    if (!m_centered) {
        m_centered = true;
        centerOnScreen();
    }
}

void ChromeDialog::centerOnScreen() {
    QScreen *scr = QGuiApplication::screenAt(QCursor::pos());
    if (!scr) {
        scr = QGuiApplication::primaryScreen();
    }
    if (!scr) {
        return;
    }
    QRect frame = frameGeometry();
    frame.moveCenter(utils::availableScreenGeometry(scr).center());
    move(frame.topLeft());
}

// ---- PrefsCheckBox ----

PrefsCheckBox::PrefsCheckBox(
    const QString &text, QWidget *parent, bool indicatorOnRight)
    : QCheckBox(text, parent), m_indicatorOnRight(indicatorOnRight) {
    setFixedHeight(kRowHeight);
    setSizePolicy(
        indicatorOnRight ? QSizePolicy::Expanding : QSizePolicy::Minimum,
        QSizePolicy::Fixed);
    setAttribute(Qt::WA_Hover, true);
}

QSize PrefsCheckBox::sizeHint() const {
    const int textW = fontMetrics().horizontalAdvance(text()) + 1;
    const int width = m_indicatorOnRight ? (textW + kTextGap + kBoxSize + kBoxLeft)
                                         : (kTextIndent + textW);
    return QSize(width, kRowHeight);
}

QSize PrefsCheckBox::minimumSizeHint() const {
    return sizeHint();
}

QRectF PrefsCheckBox::indicatorRect() const {
    const double left = m_indicatorOnRight
                            ? static_cast<double>(width() - kBoxLeft - kBoxSize)
                            : static_cast<double>(kBoxLeft);
    return QRectF(
        left,
        (height() - kBoxSize) / 2.0,
        kBoxSize,
        kBoxSize);
}

bool PrefsCheckBox::hitButton(const QPoint &pos) const {
    const QRectF box = indicatorRect();
    if (box.contains(QPointF(pos))) {
        return true;
    }
    return QCheckBox::hitButton(pos);
}

void PrefsCheckBox::enterEvent(QEnterEvent *event) {
    QCheckBox::enterEvent(event);
    update();
}

void PrefsCheckBox::leaveEvent(QEvent *event) {
    QCheckBox::leaveEvent(event);
    update();
}

void PrefsCheckBox::paintEvent(QPaintEvent *) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);

    const QRectF box = indicatorRect();
    const bool checked = isChecked();
    const bool enabled = isEnabled();
    const bool hovered = underMouse() && enabled;

    QColor fill;
    QColor border;
    if (checked) {
        fill = QColor(enabled ? QStringLiteral("#4CAF50") : QStringLiteral("#33573a"));
        border = QColor(enabled ? QStringLiteral("#66BB6A") : QStringLiteral("#3f6646"));
    } else {
        fill = QColor(enabled ? QStringLiteral("#1c1c1c") : QStringLiteral("#232323"));
        if (!enabled) {
            border = QColor(QStringLiteral("#3a3a3a"));
        } else {
            border = QColor(hovered ? QStringLiteral("#6a6a6a") : QStringLiteral("#4a4a4a"));
        }
    }

    painter.setBrush(fill);
    painter.setPen(QPen(border, 1.0));
    painter.drawRoundedRect(box.adjusted(0.5, 0.5, -0.5, -0.5), 3.5, 3.5);

    if (checked) {
        painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
        const QPixmap tick = utils::iconPixmap(
            QStringLiteral("check"),
            QStringLiteral("#ffffff"),
            kTickSize,
            0.0,
            devicePixelRatioF());
        const double half = kTickSize / 2.0;
        painter.drawPixmap(
            static_cast<int>(std::llround(box.center().x() - half)),
            static_cast<int>(std::llround(box.center().y() - half)),
            tick);
    }

    if (focus_ring::isFocusVisible(this)) {
        const QString ringColor = hovered
                                      ? QLatin1String(theme::kFocusRingHoverColor)
                                      : QLatin1String(theme::kFocusRingColor);
        QPen focusPen(QColor(ringColor), 1.5);
        focusPen.setStyle(Qt::SolidLine);
        painter.setPen(focusPen);
        painter.setBrush(Qt::NoBrush);
        painter.drawRoundedRect(box.adjusted(-2.0, -2.0, 2.0, 2.0), 5.5, 5.5);
    }

    const QPalette::ColorGroup group = enabled ? QPalette::Active : QPalette::Disabled;
    painter.setPen(palette().color(group, QPalette::WindowText));
    painter.setFont(font());

    double textLeft = 0.0;
    double textWidth = 0.0;
    if (m_indicatorOnRight) {
        textLeft = 0.0;
        textWidth = box.left() - kTextGap;
    } else {
        textLeft = box.right() + kTextGap;
        textWidth = width() - textLeft;
    }
    painter.drawText(
        QRectF(textLeft, 0.0, std::max(0.0, textWidth), height()),
        Qt::AlignLeft | Qt::AlignVCenter,
        text());
}

// ---- NoteSizeCounter ----

NoteSizeCounter::NoteSizeCounter(int minimum, int maximum, int value, QWidget *parent)
    : QWidget(parent),
      m_minimum(minimum),
      m_maximum(maximum),
      m_value(std::clamp(value, minimum, maximum)) {
    setObjectName(QStringLiteral("noteSizeCounter"));
    setFixedSize(kFocusGutter * 2 + kStepWidth * 2 + kValueWidth, kFocusGutter * 2 + kHeight);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_Hover, true);
    setAccessibleName(QStringLiteral("Note text size"));

    m_decrementBtn = makeButton(
        QStringLiteral("noteSizeDecrement"), QStringLiteral("Decrease note text size"));
    connect(m_decrementBtn, &QToolButton::clicked, this, [this]() { step(-1); });

    m_valueLabel = new QLabel(this);
    m_valueLabel->setObjectName(QStringLiteral("noteSizeValue"));
    m_valueLabel->setFixedSize(kValueWidth, kHeight);
    m_valueLabel->setAlignment(Qt::AlignCenter);
    m_valueLabel->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    applyFont(m_valueLabel, 8.0);
    QPalette labelPal = m_valueLabel->palette();
    labelPal.setColor(QPalette::WindowText, QColor(QStringLiteral("#ffffff")));
    labelPal.setColor(QPalette::Text, QColor(QStringLiteral("#ffffff")));
    m_valueLabel->setPalette(labelPal);

    m_incrementBtn = makeButton(
        QStringLiteral("noteSizeIncrement"), QStringLiteral("Increase note text size"));
    connect(m_incrementBtn, &QToolButton::clicked, this, [this]() { step(1); });

    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(kFocusGutter, kFocusGutter, kFocusGutter, kFocusGutter);
    layout->setSpacing(0);
    layout->addWidget(m_decrementBtn);
    layout->addWidget(m_valueLabel);
    layout->addWidget(m_incrementBtn);

    syncUi();
}

QToolButton *NoteSizeCounter::makeButton(const QString &objectName, const QString &tooltip) {
    auto *btn = new QToolButton(this);
    btn->setObjectName(objectName);
    btn->setFixedSize(kStepWidth, kHeight);
    btn->setFocusPolicy(Qt::NoFocus);
    btn->setCursor(Qt::PointingHandCursor);
    btn->setToolTip(tooltip);
    btn->setAccessibleName(tooltip);
    btn->setAttribute(Qt::WA_Hover, true);
    btn->setAutoRepeat(true);
    btn->setAutoRepeatDelay(400);
    btn->setAutoRepeatInterval(80);
    btn->setStyleSheet(
        QStringLiteral(
            "QToolButton#%1 {"
            "  background: transparent;"
            "  border: none;"
            "  padding: 0px;"
            "}")
            .arg(objectName));
    btn->installEventFilter(this);
    return btn;
}

bool NoteSizeCounter::eventFilter(QObject *obj, QEvent *event) {
    if (obj == m_decrementBtn || obj == m_incrementBtn) {
        switch (event->type()) {
        case QEvent::Enter:
        case QEvent::Leave:
        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonRelease:
        case QEvent::EnabledChange:
            update();
            break;
        default:
            break;
        }
    }
    return QWidget::eventFilter(obj, event);
}

void NoteSizeCounter::setValue(int value) {
    const int clamped = std::clamp(value, m_minimum, m_maximum);
    if (clamped == m_value) {
        return;
    }
    m_value = clamped;
    syncUi();
    emit valueChanged(clamped);
}

void NoteSizeCounter::step(int delta) {
    setValue(m_value + delta);
}

void NoteSizeCounter::syncUi() {
    m_valueLabel->setText(QStringLiteral("%1 pt").arg(m_value));
    m_valueLabel->setAccessibleName(QStringLiteral("Note text size: %1 points").arg(m_value));
    setAccessibleDescription(
        QStringLiteral("Use the minus and plus buttons or the arrow keys; current size %1 points.")
            .arg(m_value));
    m_decrementBtn->setEnabled(m_value > m_minimum);
    m_incrementBtn->setEnabled(m_value < m_maximum);
    update();
}

void NoteSizeCounter::enterEvent(QEnterEvent *event) {
    QWidget::enterEvent(event);
    update();
}

void NoteSizeCounter::leaveEvent(QEvent *event) {
    QWidget::leaveEvent(event);
    update();
}

QRectF NoteSizeCounter::bodyRect() const {
    return QRectF(
        kFocusGutter, kFocusGutter, width() - kFocusGutter * 2, kHeight);
}

QRectF NoteSizeCounter::readoutRect() const {
    const QRectF body = bodyRect();
    return QRectF(body.left() + kStepWidth, body.top(), kValueWidth, kHeight);
}

QColor NoteSizeCounter::buttonFill(const QToolButton *btn) const {
    if (!isEnabled() || !btn->isEnabled()) {
        return QColor(QStringLiteral("#33573a"));
    }
    if (btn->isDown()) {
        return QColor(QStringLiteral("#46a049"));
    }
    if (btn->underMouse()) {
        return QColor(QStringLiteral("#5cbf60"));
    }
    return QColor(QStringLiteral("#4caf50"));
}

void NoteSizeCounter::paintGlyph(
    QPainter &painter, const QToolButton *btn, bool plus) const {
    const QPointF center = QRectF(btn->geometry()).center();
    constexpr double half = kGlyphPx / 2.0;
    const bool enabled = isEnabled() && btn->isEnabled();
    QPen pen(QColor(enabled ? QStringLiteral("#ffffff") : QStringLiteral("#9a9a9a")), 1.5);
    pen.setCapStyle(Qt::RoundCap);
    painter.setPen(pen);
    painter.drawLine(QLineF(center.x() - half, center.y(), center.x() + half, center.y()));
    if (plus) {
        painter.drawLine(QLineF(center.x(), center.y() - half, center.x(), center.y() + half));
    }
}

QPainterPath NoteSizeCounter::endCellOutline(
    const QRectF &outer, bool leftSide, double radius) const {
    QPainterPath path;
    const QRectF body = bodyRect();
    if (leftSide) {
        const double seam = body.left() + kStepWidth;
        path.moveTo(seam, outer.top());
        path.lineTo(outer.left() + radius, outer.top());
        path.quadTo(outer.left(), outer.top(), outer.left(), outer.top() + radius);
        path.lineTo(outer.left(), outer.bottom() - radius);
        path.quadTo(outer.left(), outer.bottom(), outer.left() + radius, outer.bottom());
        path.lineTo(seam, outer.bottom());
    } else {
        const double seam = body.right() - kStepWidth;
        path.moveTo(seam, outer.top());
        path.lineTo(outer.right() - radius, outer.top());
        path.quadTo(outer.right(), outer.top(), outer.right(), outer.top() + radius);
        path.lineTo(outer.right(), outer.bottom() - radius);
        path.quadTo(outer.right(), outer.bottom(), outer.right() - radius, outer.bottom());
        path.lineTo(seam, outer.bottom());
    }
    return path;
}

void NoteSizeCounter::paintEvent(QPaintEvent *) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);

    const QRectF body = bodyRect();
    QPainterPath path;
    path.addRoundedRect(body, kRadius, kRadius);

    painter.save();
    painter.setClipPath(path);
    painter.fillRect(
        QRectF(body.left(), body.top(), kStepWidth, kHeight), buttonFill(m_decrementBtn));

    const QRectF readout = readoutRect();
    QLinearGradient readoutFill(readout.topLeft(), readout.bottomLeft());
    readoutFill.setColorAt(0.0, QColor(QStringLiteral("#171717")));
    readoutFill.setColorAt(0.5, QColor(QStringLiteral("#1c1c1c")));
    readoutFill.setColorAt(1.0, QColor(QStringLiteral("#212121")));
    painter.fillRect(readout, readoutFill);

    painter.fillRect(
        QRectF(body.right() - kStepWidth, body.top(), kStepWidth, kHeight),
        buttonFill(m_incrementBtn));
    painter.restore();

    const bool focused = focus_ring::isFocusVisible(this);
    const bool enabled = isEnabled();
    const bool hovered = enabled &&
                         (underMouse() || m_decrementBtn->underMouse() ||
                          m_incrementBtn->underMouse());

    QColor rim;
    if (focused && hovered) {
        rim = QColor(QLatin1String(theme::kFocusRingHoverColor));
    } else if (focused) {
        rim = QColor(QLatin1String(theme::kFocusRingColor));
    } else if (hovered) {
        rim = QColor(QStringLiteral("#81c784"));
    } else {
        rim = QColor(QLatin1String(theme::kFocusRingHoverColor));
    }

    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(rim, 1.0));
    const QRectF inner = body.adjusted(0.5, 0.5, -0.5, -0.5);
    painter.drawPath(endCellOutline(inner, true, kRadius - 0.5));
    painter.drawPath(endCellOutline(inner, false, kRadius - 0.5));

    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, false);
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(QColor(QStringLiteral("#4a4a4a")), 1.0));
    painter.drawRect(readout.adjusted(0.5, 0.5, -0.5, -0.5));
    painter.restore();

    if (focused && enabled) {
        const QRectF ring = body.adjusted(-1.25, -1.25, 1.25, 1.25);
        painter.setPen(QPen(rim, 1.5));
        painter.drawPath(endCellOutline(ring, true, kRadius + 1.25));
        painter.drawPath(endCellOutline(ring, false, kRadius + 1.25));
    }

    paintGlyph(painter, m_decrementBtn, false);
    paintGlyph(painter, m_incrementBtn, true);
}

void NoteSizeCounter::keyPressEvent(QKeyEvent *event) {
    switch (event->key()) {
    case Qt::Key_Left:
    case Qt::Key_Down:
        step(-1);
        event->accept();
        return;
    case Qt::Key_Right:
    case Qt::Key_Up:
        step(1);
        event->accept();
        return;
    case Qt::Key_PageDown:
        step(-2);
        event->accept();
        return;
    case Qt::Key_PageUp:
        step(2);
        event->accept();
        return;
    case Qt::Key_Home:
        setValue(m_minimum);
        event->accept();
        return;
    case Qt::Key_End:
        setValue(m_maximum);
        event->accept();
        return;
    default:
        break;
    }
    QWidget::keyPressEvent(event);
}

void NoteSizeCounter::wheelEvent(QWheelEvent *event) {
    const int delta = event->angleDelta().y();
    if (delta == 0) {
        QWidget::wheelEvent(event);
        return;
    }
    step(delta > 0 ? 1 : -1);
    event->accept();
}

// ---- SettingsPage ----

SettingsPage::SettingsPage(
    std::optional<bool> trayAvailable,
    std::optional<bool> xcbAvailable,
    QWidget *parent)
    : QWidget(parent) {
    setObjectName(QStringLiteral("settingsPage"));
    theme::pinPalette(this);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(24, 24, 24, 20);
    layout->setSpacing(0);

    const auto settings = appSettings();
    const int noteSize = config::clampNoteFontSizeVariant(
        settings->value(QString::fromLatin1(config::kSettingNoteFontSize), config::kFontSize));

    auto makeRow = [](QLabel *icon, QWidget *control, int stretch = 0, int rightMargin = 0) {
        auto *row = new QHBoxLayout();
        row->setContentsMargins(PrefsCheckBox::kBoxLeft, 0, rightMargin, 0);
        row->setSpacing(PrefsCheckBox::kTextGap);
        row->addWidget(icon, 0, Qt::AlignVCenter);
        row->addWidget(control, stretch, Qt::AlignVCenter);
        return row;
    };

    auto *autostartIcon = makeSettingIcon(QStringLiteral("rocket"));
    m_autostartCb = new PrefsCheckBox(
        QStringLiteral("Launch on system startup"), this, true);
    applyFont(m_autostartCb, 10.5);
    m_autostartCb->setChecked(autostart::isEnabled());
    connect(m_autostartCb, &QCheckBox::toggled, this, &SettingsPage::onAutostartToggled);
    layout->addLayout(makeRow(autostartIcon, m_autostartCb, 1));
    layout->addSpacing(16);

    m_hideDockIcon = makeSettingIcon(QStringLiteral("eye-off"));
    m_hideDockCb = new PrefsCheckBox(
        QStringLiteral("Hide notes from the dock and taskbar"), this, true);
    applyFont(m_hideDockCb, 10.5);
    m_hideDockCb->setChecked(
        settings->value(QString::fromLatin1(config::kSettingHideFromDock), false).toBool());
    connect(m_hideDockCb, &QCheckBox::toggled, this, &SettingsPage::onHideDockToggled);
    layout->addLayout(makeRow(m_hideDockIcon, m_hideDockCb, 1));

    m_hideDockNote = new theme::ThemedLabel(
        QStringLiteral("Notes stay open and reachable from the tray. This also removes them from Alt-Tab."),
        theme::ThemedLabel::Role::Secondary,
        9.5,
        false,
        this);
    m_hideDockNote->setWordWrap(true);
    auto *helperRow = new QHBoxLayout();
    helperRow->setContentsMargins(PrefsCheckBox::kTextIndent, 0, 0, 0);
    helperRow->addWidget(m_hideDockNote, 1);
    layout->addSpacing(8);
    layout->addLayout(helperRow);
    layout->addSpacing(28);

    m_autoCollapseIcon = makeSettingIcon(QStringLiteral("minimize"));
    m_autoCollapseCb = new PrefsCheckBox(
        QStringLiteral("Collapse unpinned notes when unfocused"), this, true);
    applyFont(m_autoCollapseCb, 10.5);
    m_autoCollapseCb->setChecked(
        settings
            ->value(
                QString::fromLatin1(config::kSettingAutoCollapseOnBlur),
                config::kDefaultAutoCollapseOnBlur)
            .toBool());
    connect(m_autoCollapseCb, &QCheckBox::toggled, this, &SettingsPage::onAutoCollapseToggled);
    layout->addLayout(makeRow(m_autoCollapseIcon, m_autoCollapseCb, 1));

    m_autoCollapseNote = new theme::ThemedLabel(
        QStringLiteral(
            "Unpinned notes fold into a floating circle when you switch windows. "
            "Use \u2022\u2022\u2022 \u2192 Keep on desktop to leave a note open on your desktop."),
        theme::ThemedLabel::Role::Secondary,
        9.5,
        false,
        this);
    m_autoCollapseNote->setWordWrap(true);
    auto *autoCollapseHelper = new QHBoxLayout();
    autoCollapseHelper->setContentsMargins(PrefsCheckBox::kTextIndent, 0, 0, 0);
    autoCollapseHelper->addWidget(m_autoCollapseNote, 1);
    layout->addSpacing(8);
    layout->addLayout(autoCollapseHelper);
    layout->addSpacing(28);

    auto *autoDeleteIcon = makeSettingIcon(QStringLiteral("trash"));
    m_autoDeleteEmptyCb = new PrefsCheckBox(
        QStringLiteral("Automatically delete empty notes on close"), this, true);
    applyFont(m_autoDeleteEmptyCb, 10.5);
    m_autoDeleteEmptyCb->setChecked(
        settings
            ->value(
                QString::fromLatin1(config::kSettingAutoDeleteEmpty),
                config::kDefaultAutoDeleteEmpty)
            .toBool());
    connect(
        m_autoDeleteEmptyCb,
        &QCheckBox::toggled,
        this,
        &SettingsPage::onAutoDeleteEmptyToggled);
    layout->addLayout(makeRow(autoDeleteIcon, m_autoDeleteEmptyCb, 1));

    layout->addSpacing(16);
    layout->addWidget(new Divider(this));
    layout->addSpacing(16);

    auto *noteSizeIcon = makeSettingIcon(QStringLiteral("text-size"));
    auto *noteSizeLabel = new QLabel(QStringLiteral("Note text size"), this);
    noteSizeLabel->setObjectName(QStringLiteral("noteSizeSettingLabel"));
    applyFont(noteSizeLabel, 10.5);

    m_noteSizeCounter = new NoteSizeCounter(
        config::kMinNoteFontSize, config::kMaxNoteFontSize, noteSize, this);
    connect(
        m_noteSizeCounter,
        &NoteSizeCounter::valueChanged,
        this,
        &SettingsPage::onNoteFontSizeChanged);

    auto *sizeRow = makeRow(
        noteSizeIcon,
        noteSizeLabel,
        0,
        PrefsCheckBox::kBoxLeft - NoteSizeCounter::kFocusGutter);
    sizeRow->addStretch();
    sizeRow->addWidget(m_noteSizeCounter, 0, Qt::AlignVCenter);
    layout->addLayout(sizeRow);

    auto *noteSizeNote = new theme::ThemedLabel(
        QStringLiteral("Applies to all notes"),
        theme::ThemedLabel::Role::Secondary,
        9.5,
        false,
        this);
    noteSizeNote->setWordWrap(true);
    auto *noteHelperRow = new QHBoxLayout();
    noteHelperRow->setContentsMargins(PrefsCheckBox::kTextIndent, 0, 0, 0);
    noteHelperRow->addWidget(noteSizeNote, 1);
    layout->addSpacing(8);
    layout->addLayout(noteHelperRow);

    const bool hasTray = trayAvailable.value_or(QSystemTrayIcon::isSystemTrayAvailable());
    const bool hasXcb =
        xcbAvailable.value_or(QApplication::platformName() == QLatin1String("xcb"));

    if (!hasTray) {
        disableHideDock(QStringLiteral(
            "Unavailable: no system tray on this desktop, so hiding the dock icon would leave no way to reach your notes."));
    } else if (!hasXcb) {
        disableHideDock(QStringLiteral(
            "Unavailable: hiding from the dock needs X11 or XWayland."));
    }

    if (!hasXcb) {
        disableAutoCollapse(QStringLiteral(
            "Unavailable: collapsing to an always-on-top circle needs X11 or XWayland."));
    }

    m_statusLabel = new theme::ThemedLabel(
        QString(), theme::ThemedLabel::Role::Error, 9.0, false, this);
    m_statusLabel->setWordWrap(true);
    layout->addSpacing(8);
    auto *statusRow = new QHBoxLayout();
    statusRow->setContentsMargins(PrefsCheckBox::kTextIndent, 0, 0, 0);
    statusRow->addWidget(m_statusLabel, 1);
    layout->addLayout(statusRow);
    layout->addStretch();
}

QLabel *SettingsPage::makeSettingIcon(const QString &name) {
    auto *icon = new widgets::DprPixmapLabel(
        [name](double dpr) {
            return utils::iconPixmap(name, QStringLiteral("#f2f2f2"), kChromeIconPx, 0.0, dpr);
        },
        this);
    icon->setObjectName(QStringLiteral("settingIcon_") + name);
    icon->setFixedSize(PrefsCheckBox::kBoxSize, PrefsCheckBox::kBoxSize);
    icon->setAlignment(Qt::AlignCenter);
    icon->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    return icon;
}

void SettingsPage::disableHideDock(const QString &reason) {
    m_hideDockCb->blockSignals(true);
    m_hideDockCb->setChecked(false);
    m_hideDockCb->blockSignals(false);
    m_hideDockCb->setEnabled(false);
    m_hideDockCb->setToolTip(reason);
    m_hideDockNote->setText(reason);
    if (auto *dprIcon = qobject_cast<widgets::DprPixmapLabel *>(m_hideDockIcon)) {
        dprIcon->setPixmapProvider([](double dpr) {
            return utils::iconPixmap(
                QStringLiteral("eye-off"), QStringLiteral("#a4a4a4"), kChromeIconPx, 0.0, dpr);
        });
    } else {
        m_hideDockIcon->setPixmap(utils::iconPixmap(
            QStringLiteral("eye-off"), QStringLiteral("#a4a4a4"), kChromeIconPx));
    }
}

void SettingsPage::disableAutoCollapse(const QString &reason) {
    m_autoCollapseCb->blockSignals(true);
    m_autoCollapseCb->setChecked(false);
    m_autoCollapseCb->blockSignals(false);
    m_autoCollapseCb->setEnabled(false);
    m_autoCollapseCb->setToolTip(reason);
    m_autoCollapseNote->setText(reason);
    if (auto *dprIcon = qobject_cast<widgets::DprPixmapLabel *>(m_autoCollapseIcon)) {
        dprIcon->setPixmapProvider([](double dpr) {
            return utils::iconPixmap(
                QStringLiteral("minimize"), QStringLiteral("#a4a4a4"), kChromeIconPx, 0.0, dpr);
        });
    } else {
        m_autoCollapseIcon->setPixmap(utils::iconPixmap(
            QStringLiteral("minimize"), QStringLiteral("#a4a4a4"), kChromeIconPx));
    }
}

void SettingsPage::onNoteFontSizeChanged(int pointSize) {
    const auto settings = appSettings();
    settings->setValue(QString::fromLatin1(config::kSettingNoteFontSize), pointSize);
    settings->sync();
    emit noteFontSizeChanged(pointSize);
}

void SettingsPage::onHideDockToggled(bool checked) {
    const auto settings = appSettings();
    settings->setValue(QString::fromLatin1(config::kSettingHideFromDock), checked);
    settings->sync();
    emit hideFromDockChanged(checked);
}

void SettingsPage::onAutoCollapseToggled(bool checked) {
    const auto settings = appSettings();
    settings->setValue(QString::fromLatin1(config::kSettingAutoCollapseOnBlur), checked);
    settings->sync();
    emit autoCollapseChanged(checked);
}

void SettingsPage::onAutoDeleteEmptyToggled(bool checked) {
    const auto settings = appSettings();
    settings->setValue(QString::fromLatin1(config::kSettingAutoDeleteEmpty), checked);
    settings->sync();
}

void SettingsPage::onAutostartToggled(bool checked) {
    try {
        autostart::setEnabled(checked);
        m_statusLabel->clear();
    } catch (const std::exception &e) {
        m_autostartCb->blockSignals(true);
        m_autostartCb->setChecked(autostart::isEnabled());
        m_autostartCb->blockSignals(false);
        m_statusLabel->setText(
            QStringLiteral("Could not update autostart: %1").arg(QString::fromUtf8(e.what())));
    }
}

// ---- ShortcutsPage ----

ShortcutsPage::ShortcutsPage(QWidget *parent) : QWidget(parent) {
    setObjectName(QStringLiteral("shortcutsPage"));
    theme::pinPalette(this);

    QFont keycapFont(QStringLiteral("monospace"));
    keycapFont.setStyleHint(QFont::Monospace);
    keycapFont.setPointSize(9);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(24, 24, 20, 20);
    layout->setSpacing(0);

    const auto &sections = config::shortcutReference();
    for (int i = 0; i < sections.size(); ++i) {
        if (i > 0) {
            layout->addSpacing(16);
            layout->addWidget(new Divider(this));
            layout->addSpacing(16);
        }
        const auto &sec = sections.at(i);
        auto *heading = new QLabel(sec.section, this);
        applyFont(heading, 11.0, true);
        layout->addWidget(heading);
        layout->addSpacing(8);

        for (const auto &entry : sec.entries) {
            auto *row = new ShortcutRow(entry.keys, entry.description, keycapFont, this);
            m_keycapLabels.append(row->keycap());
            layout->addWidget(row);
        }

        if (sec.section == QLatin1String("Lists")) {
            auto *note = new theme::ThemedLabel(
                QLatin1String(config::kShortcutReferenceFootnote),
                theme::ThemedLabel::Role::Secondary,
                9.5,
                false,
                this);
            note->setWordWrap(true);
            layout->addSpacing(8);
            layout->addWidget(note);
        }
    }

    layout->addStretch();
}

// ---- AboutPage ----

AboutPage::AboutPage(QWidget *parent) : QWidget(parent) {
    setObjectName(QStringLiteral("aboutPage"));
    theme::pinPalette(this);

    constexpr const char *kContactEmail = "aungthura.htun.contact@gmail.com";

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(40, 0, 40, 0);
    layout->setSpacing(0);
    layout->addStretch(1);

    auto *header = new QHBoxLayout();
    header->setSpacing(12);

    auto *iconLabel = new widgets::DprPixmapLabel(
        [](double dpr) { return utils::appIconPixmap(56, dpr); }, this);
    iconLabel->setFixedSize(56, 56);
    header->addStretch();
    header->addWidget(iconLabel, 0, Qt::AlignVCenter);

    auto *nameBlock = new QWidget(this);
    auto *blockLayout = new QVBoxLayout(nameBlock);
    blockLayout->setContentsMargins(0, 3, 0, 0);
    blockLayout->setSpacing(1);

    auto *name = new QLabel(QStringLiteral("Washi"), nameBlock);
    applyFont(name, 16.0, true);
    name->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);

    m_versionLabel = new theme::ThemedLabel(
        QStringLiteral("Version %1").arg(QLatin1String(kVersion)),
        theme::ThemedLabel::Role::Secondary,
        10.0,
        false,
        nameBlock);
    m_versionLabel->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);

    blockLayout->addWidget(name);
    blockLayout->addWidget(m_versionLabel);
    blockLayout->addStretch();
    nameBlock->setFixedHeight(56);
    header->addWidget(nameBlock, 0, Qt::AlignVCenter);
    header->addStretch();
    layout->addLayout(header);

    layout->addSpacing(24);

    auto *tagline = new QLabel(
        QStringLiteral(
            "Bring color, warmth, and the timeless simplicity of paper stickies to your Linux desktop."),
        this);
    tagline->setWordWrap(true);
    tagline->setAlignment(Qt::AlignCenter);
    applyFont(tagline, 12.0);
    layout->addWidget(tagline);

    layout->addSpacing(28);

    auto *dividerRow = new QHBoxLayout();
    dividerRow->setContentsMargins(22, 0, 22, 0);
    dividerRow->addWidget(new Divider(this));
    layout->addLayout(dividerRow);

    layout->addSpacing(24);

    auto *meta = new theme::ThemedLabel(
        QStringLiteral("\u00A9 2026-2027 Aung Thura Tun \u00B7 License: GPL-3.0-or-later"),
        theme::ThemedLabel::Role::Secondary,
        9.5,
        false,
        this);
    meta->setAlignment(Qt::AlignCenter);
    layout->addWidget(meta);

    m_builtWithLabel = new theme::ThemedLabel(
        QStringLiteral("Built with C++ and Qt 6"),
        theme::ThemedLabel::Role::Secondary,
        9.5,
        false,
        this);
    m_builtWithLabel->setAlignment(Qt::AlignCenter);
    layout->addSpacing(6);
    layout->addWidget(m_builtWithLabel);

    auto *iconsCredit = new theme::ThemedLabel(
        QStringLiteral("Icons: Tabler Icons (MIT)"),
        theme::ThemedLabel::Role::Secondary,
        9.5,
        false,
        this);
    iconsCredit->setAlignment(Qt::AlignCenter);
    layout->addSpacing(6);
    layout->addWidget(iconsCredit);

    m_contactLink = new MailtoLink(QLatin1String(kContactEmail), this);
    connect(m_contactLink, &MailtoLink::clicked, this, &AboutPage::openContactEmail);
    layout->addSpacing(6);
    layout->addWidget(m_contactLink, 0, Qt::AlignHCenter);

    m_contactStatus = new theme::ThemedLabel(
        QString(), theme::ThemedLabel::Role::Secondary, 9.0, false, this);
    m_contactStatus->setAlignment(Qt::AlignCenter);
    m_contactStatus->setVisible(false);
    layout->addSpacing(4);
    layout->addWidget(m_contactStatus);

    m_contactStatusTimer = new QTimer(this);
    m_contactStatusTimer->setSingleShot(true);
    m_contactStatusTimer->setInterval(3000);
    connect(m_contactStatusTimer, &QTimer::timeout, this, &AboutPage::hideContactStatus);

    layout->addStretch(1);
}

void AboutPage::openContactEmail() {
    const QString email = QStringLiteral("aungthura.htun.contact@gmail.com");
    if (QClipboard *cb = QApplication::clipboard()) {
        cb->setText(email);
    }
    QDesktopServices::openUrl(QUrl(QStringLiteral("mailto:") + email));
    m_contactStatus->setText(QStringLiteral("Email address copied to clipboard."));
    m_contactStatus->setVisible(true);
    m_contactStatusTimer->start();
}

void AboutPage::hideContactStatus() {
    m_contactStatus->setVisible(false);
    m_contactStatus->clear();
}

// ---- PreferencesWindow ----

PreferencesWindow::PreferencesWindow(
    std::optional<bool> trayAvailable,
    std::optional<bool> xcbAvailable,
    QWidget *parent)
    : ChromeDialog(QStringLiteral("Settings"), parent) {
    setObjectName(QStringLiteral("preferencesWindow"));
    setModal(false);

    m_stack = new QStackedWidget(this);
    m_stack->setObjectName(QStringLiteral("prefsStack"));
    m_stack->setFrameShape(QFrame::NoFrame);
    m_stack->setAutoFillBackground(false);
    theme::pinPalette(m_stack, QLatin1String(theme::kChromeCardColor));

    auto *body = new BookmarkBody(this);
    auto *sidebar = new QWidget(body);
    sidebar->setObjectName(QStringLiteral("prefsSidebar"));
    sidebar->setFixedWidth(BookmarkTab::kCardEdge + BookmarkTab::kOverlap);
    auto *sidebarLayout = new QVBoxLayout(sidebar);
    sidebarLayout->setContentsMargins(0, 24, 0, 0);
    sidebarLayout->setSpacing(8);

    struct NavItem {
        const char *key;
        const char *label;
        const char *icon;
    };
    static constexpr std::array<NavItem, 3> kNavItems = {{
        {"settings", "Settings", "settings"},
        {"shortcuts", "Keyboard Shortcuts", "keyboard"},
        {"about", "About", "info-circle"},
    }};

    auto *navGroup = new QButtonGroup(this);
    navGroup->setExclusive(true);
    for (const NavItem &item : kNavItems) {
        const QString key = QLatin1String(item.key);
        auto *btn = new BookmarkTab(
            QLatin1String(item.label), QLatin1String(item.icon), sidebar);
        btn->setObjectName(QStringLiteral("prefsNavButton"));
        navGroup->addButton(btn);
        sidebarLayout->addWidget(btn);
        m_navButtons[key] = btn;
        connect(btn, &QPushButton::clicked, this, [this, key]() { showPage(key); });
    }
    sidebarLayout->addStretch();

    m_settingsPage = new SettingsPage(trayAvailable, xcbAvailable, this);
    m_shortcutsPage = new ShortcutsPage(this);
    m_aboutPage = new AboutPage(this);

    const std::array<std::pair<const char *, QWidget *>, 3> pageList = {{
        {"settings", m_settingsPage},
        {"shortcuts", m_shortcutsPage},
        {"about", m_aboutPage},
    }};
    for (const auto &[keyRaw, pageWidget] : pageList) {
        const QString key = QLatin1String(keyRaw);
        auto *scroll = new PageScroll(pageWidget, this);
        m_pages[key] = scroll;
        m_stack->addWidget(scroll);
    }

    connect(
        m_settingsPage,
        &SettingsPage::hideFromDockChanged,
        this,
        &PreferencesWindow::hideFromDockChanged);
    connect(
        m_settingsPage,
        &SettingsPage::autoCollapseChanged,
        this,
        &PreferencesWindow::autoCollapseChanged);
    connect(
        m_settingsPage,
        &SettingsPage::noteFontSizeChanged,
        this,
        &PreferencesWindow::noteFontSizeChanged);

    auto *contentCard = new ContentCard(body);
    auto *cardLayout = new QVBoxLayout(contentCard);
    cardLayout->setContentsMargins(0, 0, 0, 0);
    cardLayout->setSpacing(0);
    cardLayout->addWidget(m_stack);
    contentCard->raiseOverlay();

    body->setWidgets(sidebar, contentCard, BookmarkTab::kCardEdge, BookmarkTab::kOverlap);

    auto *bodyRow = new QHBoxLayout();
    bodyRow->setContentsMargins(kShellGap, 0, kShellGap, 0);
    bodyRow->addWidget(body);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, kShellGap);
    layout->setSpacing(0);
    layout->addWidget(chromeHeader());
    layout->addSpacing(kShellGap);
    layout->addLayout(bodyRow, 1);
    layout->addSpacing(kShellGap);

    auto *btnRow = new QHBoxLayout();
    btnRow->setContentsMargins(0, 0, kShellGap, 0);
    btnRow->addStretch();
    m_closeBtn = new QPushButton(QStringLiteral("Close"), this);
    m_closeBtn->setObjectName(QStringLiteral("prefsCloseButton"));
    m_closeBtn->setFixedSize(112, 34);
    m_closeBtn->setDefault(true);
    m_closeBtn->setCursor(Qt::PointingHandCursor);
    applyFont(m_closeBtn, 10.5);
    m_closeBtn->setStyleSheet(QLatin1String(kCloseQss));
    connect(m_closeBtn, &QPushButton::clicked, this, &QDialog::accept);
    btnRow->addWidget(m_closeBtn);
    layout->addLayout(btnRow);

    showPage(QStringLiteral("settings"));
    fitToScreen();
}

QString PreferencesWindow::currentPage() const {
    QWidget *curr = m_stack->currentWidget();
    for (const auto &[key, scroll] : m_pages) {
        if (scroll == curr) {
            return key;
        }
    }
    return {};
}

void PreferencesWindow::showPage(const QString &key) {
    const auto it = m_pages.find(key);
    if (it == m_pages.end()) {
        throw std::invalid_argument(
            QStringLiteral("unknown settings page: %1").arg(key).toStdString());
    }
    PageScroll *scroll = it->second;
    m_stack->setCurrentWidget(scroll);
    if (auto navIt = m_navButtons.find(key); navIt != m_navButtons.end()) {
        navIt->second->setChecked(true);
    }

    QString title = QStringLiteral("Settings");
    if (key == QLatin1String("shortcuts")) {
        title = QStringLiteral("Keyboard Shortcuts");
    } else if (key == QLatin1String("about")) {
        title = QStringLiteral("About");
    }
    setWindowTitle(title);
    chromeHeader()->setTitle(title);
    QTimer::singleShot(0, scroll, [scroll]() { scroll->reserveContentHeight(); });
}

void PreferencesWindow::fitToScreen() {
    constexpr int kDefaultW = 680;
    constexpr int kDefaultH = 620;
    constexpr int kMinW = 560;
    constexpr int kMinH = 420;
    constexpr int kScreenMargin = 48;

    int w = kDefaultW;
    int h = kDefaultH;
    QScreen *scr = QGuiApplication::screenAt(QCursor::pos());
    if (!scr) {
        scr = QGuiApplication::primaryScreen();
    }
    if (scr) {
        const QRect avail = utils::availableScreenGeometry(scr);
        w = std::max(kMinW, std::min(w, avail.width() - kScreenMargin));
        h = std::max(kMinH, std::min(h, avail.height() - kScreenMargin));
    }
    setFixedWidth(w);
    setFixedHeight(h);
}

}  // namespace washi
