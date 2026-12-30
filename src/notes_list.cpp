#include "notes_list.h"

#include "app_identity.h"
#include "focus_ring.h"
#include "shadow.h"
#include "theme.h"
#include "utils.h"
#include "widgets.h"

#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QColor>
#include <QContextMenuEvent>
#include <QCursor>
#include <QDateTime>
#include <QEnterEvent>
#include <QEvent>
#include <QFont>
#include <QHBoxLayout>
#include <QKeySequence>
#include <QLocale>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QPen>
#include <QPointF>
#include <QRectF>
#include <QScrollBar>
#include <QShortcut>
#include <QSizePolicy>
#include <QStyle>
#include <QTextDocument>
#include <QWindow>

#include <algorithm>

namespace washi {

namespace {

void stylePaletteLabel(
    QLabel *lbl,
    const QColor &color,
    double pointSize,
    QFont::Weight weight = QFont::Normal) {
    QFont font(lbl->font());
    font.setPointSizeF(pointSize);
    font.setWeight(weight);
    lbl->setFont(font);
    QPalette pal = lbl->palette();
    pal.setColor(QPalette::WindowText, color);
    pal.setColor(QPalette::Text, color);
    lbl->setPalette(pal);
}

QString normalizeSnippetText(const QString &plain, int maxChars) {
    const QStringList rawLines = plain.trimmed().split(QLatin1Char('\n'));
    QStringList nonEmpty;
    nonEmpty.reserve(rawLines.size());
    for (const QString &line : rawLines) {
        const QString trimmed = line.trimmed();
        if (!trimmed.isEmpty()) {
            nonEmpty.append(trimmed);
        }
    }
    const QString cleaned = nonEmpty.join(QLatin1Char('\n'));
    if (cleaned.size() > maxChars) {
        return cleaned.left(maxChars).trimmed() + QStringLiteral("\u2026");
    }
    return cleaned;
}

}  // namespace

QString formatNoteDate(const QString &isoStr, const QDate &today) {
    if (isoStr.isEmpty()) {
        return {};
    }
    QDate parsedDate;
    QDateTime dt = QDateTime::fromString(isoStr, Qt::ISODateWithMs);
    if (!dt.isValid()) {
        dt = QDateTime::fromString(isoStr, Qt::ISODate);
    }
    if (dt.isValid()) {
        if (dt.timeSpec() != Qt::LocalTime) {
            dt = dt.toLocalTime();
        }
        parsedDate = dt.date();
    } else if (isoStr.size() >= 10) {
        parsedDate = QDate::fromString(isoStr.left(10), QStringLiteral("yyyy-MM-dd"));
    }

    if (parsedDate.isValid()) {
        if (parsedDate == today) {
            return QStringLiteral("Today");
        }
        const QLocale c = QLocale::c();
        if (parsedDate.year() == today.year()) {
            return c.toString(parsedDate, QStringLiteral("MMM d"));
        }
        return c.toString(parsedDate, QStringLiteral("MMM d, yyyy"));
    }
    if (isoStr.size() >= 10) {
        return isoStr.left(10);
    }
    return {};
}

QString getPlainSnippet(const QString &htmlContent, int maxChars) {
    if (htmlContent.isEmpty()) {
        return {};
    }
    const QString trimmed = htmlContent.trimmed();
    if (!trimmed.startsWith(QLatin1Char('<'))) {
        return normalizeSnippetText(trimmed, maxChars);
    }
    QTextDocument doc;
    doc.setHtml(htmlContent);
    return normalizeSnippetText(doc.toPlainText(), maxChars);
}

// ---- NoteCardWidget ----

NoteCardWidget::NoteCardWidget(const storage::NoteRecord &record, QWidget *parent)
    : QFrame(parent),
      m_record(record),
      m_noteId(record.id),
      m_themeName(record.theme.isEmpty() ? QString::fromLatin1(config::kDefaultTheme) : record.theme),
      m_accentColor(themeAccentColor(m_themeName)),
      m_isOpen(record.isOpen) {
    setObjectName(QStringLiteral("noteCard"));
    setCursor(Qt::PointingHandCursor);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
    setMinimumWidth(0);
    setupUi();
    setStyleSheet(QStringLiteral(
        "QFrame#noteCard { background-color: transparent; border: none; }"));
}

QString NoteCardWidget::themeAccentColor(const QString &themeName) {
    if (themeName == QLatin1String("yellow")) {
        return QStringLiteral("#E5C100");
    }
    if (themeName == QLatin1String("green")) {
        return QStringLiteral("#78C88B");
    }
    if (themeName == QLatin1String("pink")) {
        return QStringLiteral("#F48FAA");
    }
    if (themeName == QLatin1String("purple")) {
        return QStringLiteral("#B680F2");
    }
    if (themeName == QLatin1String("blue")) {
        return QStringLiteral("#5DC3F3");
    }
    if (themeName == QLatin1String("gray")) {
        return QStringLiteral("#A8A8A8");
    }
    if (themeName == QLatin1String("charcoal")) {
        return QStringLiteral("#C9CDC6");
    }
    return QStringLiteral("#E5C100");
}

void NoteCardWidget::setupUi() {
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(14, 15, 14, 13);
    layout->setSpacing(6);

    auto *topRow = new QHBoxLayout();
    topRow->setContentsMargins(0, 0, 0, 0);
    topRow->setSpacing(8);

    m_titleLabel = new QLabel(this);
    m_titleLabel->setObjectName(QStringLiteral("noteCardTitle"));
    m_titleLabel->setWordWrap(true);
    m_titleLabel->setMinimumWidth(0);
    stylePaletteLabel(m_titleLabel, QColor(QStringLiteral("#ffffff")), 11.0, QFont::DemiBold);

    m_dateLabel = new QLabel(this);
    m_dateLabel->setObjectName(QStringLiteral("noteCardDate"));
    m_dateLabel->setMinimumWidth(0);
    m_dateLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);

    topRow->addWidget(m_titleLabel, 1);
    topRow->addWidget(m_dateLabel, 0);
    layout->addLayout(topRow);

    m_bodyLabel = new QLabel(this);
    m_bodyLabel->setObjectName(QStringLiteral("noteCardSnippet"));
    m_bodyLabel->setWordWrap(true);
    m_bodyLabel->setMinimumWidth(0);
    stylePaletteLabel(m_bodyLabel, QColor(QStringLiteral("#d4d4d4")), 10.0, QFont::Normal);
    layout->addWidget(m_bodyLabel);

    applyCardContent({});
}

void NoteCardWidget::applyCardContent(const QString &cachedPreview) {
    const QString titleText = m_record.title.value_or(QString());
    m_titleLabel->setText(titleText);
    m_titleLabel->setVisible(
        !titleText.isEmpty() && titleText != QLatin1String(config::kDefaultNoteTitle));

    m_dateLabel->setText(
        formatNoteDate(m_record.lastEdited.value_or(QString())));
    stylePaletteLabel(m_dateLabel, QColor(m_accentColor), 9.0, QFont::Medium);

    if (!cachedPreview.isEmpty()) {
        m_cachedPreview = cachedPreview;
    } else if (m_cachedPreview.isEmpty() && !m_record.content.isEmpty()) {
        m_cachedPreview = getPlainSnippet(m_record.content);
    }

    QString bodyText = m_cachedPreview;
    if (bodyText.isEmpty() && titleText.isEmpty()) {
        bodyText = QStringLiteral("Empty note");
    }
    m_bodyLabel->setText(bodyText);
}

void NoteCardWidget::updateNoteData(const storage::NoteRecord &record, const QString &cachedPreview) {
    const bool contentChanged = (m_record.content != record.content);
    m_record = record;
    m_noteId = record.id;
    setOpen(record.isOpen);
    m_themeName = record.theme.isEmpty() ? QString::fromLatin1(config::kDefaultTheme) : record.theme;
    m_accentColor = themeAccentColor(m_themeName);
    if (contentChanged) {
        m_cachedPreview.clear();
        m_cachedSearchText.clear();
    }
    applyCardContent(cachedPreview);
    updateGeometry();
    update();
}

void NoteCardWidget::setOpen(bool isOpen) {
    if (m_isOpen == isOpen) {
        return;
    }
    m_isOpen = isOpen;
    m_record.isOpen = isOpen;
    update();
}

void NoteCardWidget::paintEvent(QPaintEvent *event) {
    Q_UNUSED(event);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);

    constexpr double kRadius = 6.0;
    const double foldSize = m_isOpen ? 14.0 : 0.0;
    const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    const double x1 = r.left();
    const double y1 = r.top();
    const double x2 = r.right();
    const double y2 = r.bottom();

    QPainterPath cardPath;
    cardPath.moveTo(x1 + kRadius, y1);
    cardPath.lineTo(x2 - kRadius, y1);
    cardPath.arcTo(x2 - 2.0 * kRadius, y1, 2.0 * kRadius, 2.0 * kRadius, 90.0, -90.0);

    if (m_isOpen) {
        cardPath.lineTo(x2, y2 - foldSize);
        cardPath.lineTo(x2 - foldSize, y2);
    } else {
        cardPath.lineTo(x2, y2 - kRadius);
        cardPath.arcTo(
            x2 - 2.0 * kRadius, y2 - 2.0 * kRadius, 2.0 * kRadius, 2.0 * kRadius, 0.0, -90.0);
    }

    cardPath.lineTo(x1 + kRadius, y2);
    cardPath.arcTo(x1, y2 - 2.0 * kRadius, 2.0 * kRadius, 2.0 * kRadius, 270.0, -90.0);
    cardPath.lineTo(x1, y1 + kRadius);
    cardPath.arcTo(x1, y1, 2.0 * kRadius, 2.0 * kRadius, 180.0, -90.0);
    cardPath.closeSubpath();

    const QColor bgColor(m_hovered ? QStringLiteral("#363636") : QStringLiteral("#2b2b2b"));
    p.fillPath(cardPath, bgColor);

    p.save();
    p.setClipPath(cardPath);
    p.fillRect(QRectF(r.x(), r.y(), r.width(), 5.0), QColor(m_accentColor));
    p.restore();

    const QColor borderColor(m_hovered ? QStringLiteral("#4a4a4a") : QStringLiteral("#383838"));
    p.setPen(QPen(borderColor, 1.0));
    p.setBrush(Qt::NoBrush);
    p.drawPath(cardPath);

    if (m_isOpen) {
        QPainterPath flapPath;
        flapPath.moveTo(x2 - foldSize, y2);
        flapPath.lineTo(x2 - foldSize, y2 - foldSize);
        flapPath.lineTo(x2, y2 - foldSize);
        flapPath.closeSubpath();

        const QColor flapColor(m_hovered ? QStringLiteral("#5c5c5c") : QStringLiteral("#525252"));
        p.fillPath(flapPath, flapColor);

        p.setPen(QPen(QColor(QStringLiteral("#2d2d2d")), 1.0));
        p.drawLine(QPointF(x2 - foldSize, y2), QPointF(x2, y2 - foldSize));

        p.setPen(QPen(QColor(m_hovered ? QStringLiteral("#686868") : QStringLiteral("#5e5e5e")), 1.0));
        p.drawLine(QPointF(x2 - foldSize, y2), QPointF(x2 - foldSize, y2 - foldSize));
        p.drawLine(QPointF(x2 - foldSize, y2 - foldSize), QPointF(x2, y2 - foldSize));
    }
}

void NoteCardWidget::enterEvent(QEnterEvent *event) {
    QFrame::enterEvent(event);
    m_hovered = true;
    update();
}

void NoteCardWidget::leaveEvent(QEvent *event) {
    QFrame::leaveEvent(event);
    m_hovered = false;
    update();
}

void NoteCardWidget::mousePressEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton) {
        emit openRequested(m_noteId);
    }
    QFrame::mousePressEvent(event);
}

void NoteCardWidget::contextMenuEvent(QContextMenuEvent *event) {
    widgets::WashiMenu menu(this);
    const QIcon openIcon = utils::createControlIcon(
        QStringLiteral("external-link"),
        QLatin1String(theme::kMenuTextColor),
        theme::kMenuIconPx);
    QAction *openAction = menu.addAction(openIcon, QStringLiteral("Open note"));
    connect(openAction, &QAction::triggered, this, [this]() {
        emit openRequested(m_noteId);
    });

    const QIcon deleteIcon = utils::createTrashIcon(
        QLatin1String(theme::kMenuTextColor),
        theme::kMenuIconPx,
        QLatin1String(theme::kMenuDangerTextColor));
    QAction *deleteAction = menu.addAction(deleteIcon, QStringLiteral("Delete note"));
    deleteAction->setProperty("washiDestructive", true);
    connect(deleteAction, &QAction::triggered, this, [this]() {
        emit deleteRequested(m_noteId);
    });

    menu.exec(event->globalPos());
}

bool NoteCardWidget::matchesQuery(const QString &query) {
    if (query.isEmpty()) {
        return true;
    }
    const QString title = m_record.title.value_or(QString());
    if (title.contains(query, Qt::CaseInsensitive)) {
        return true;
    }
    if (m_cachedSearchText.isEmpty() && !m_record.content.isEmpty()) {
        m_cachedSearchText = getPlainSnippet(m_record.content, 1000);
    }
    return m_cachedSearchText.contains(query, Qt::CaseInsensitive);
}

// ---- CornerSizeGrip ----

CornerSizeGrip::CornerSizeGrip(QWidget *parent)
    : QSizeGrip(parent) {
    setObjectName(QStringLiteral("notesListSizeGrip"));
    setAttribute(Qt::WA_TranslucentBackground, true);
    setStyleSheet(QStringLiteral("QSizeGrip#notesListSizeGrip { background: transparent; }"));
    setFixedSize(widgets::kResizeCornerHintSize, widgets::kResizeCornerHintSize);
    setCursor(Qt::SizeFDiagCursor);
}

void CornerSizeGrip::setWindowActive(bool active) {
    if (m_windowActive == active) {
        return;
    }
    m_windowActive = active;
    update();
}

double CornerSizeGrip::effectiveOpacity() const {
    if (m_hovered) {
        return widgets::kResizeCornerHoverOpacity;
    }
    if (m_windowActive) {
        return widgets::kResizeCornerFocusedOpacity;
    }
    return 0.0;
}

void CornerSizeGrip::enterEvent(QEnterEvent *event) {
    m_hovered = true;
    update();
    QSizeGrip::enterEvent(event);
}

void CornerSizeGrip::leaveEvent(QEvent *event) {
    m_hovered = false;
    update();
    QSizeGrip::leaveEvent(event);
}

void CornerSizeGrip::mousePressEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton) {
        if (QWidget *win = window()) {
            if (QWindow *wh = win->windowHandle();
                wh && wh->startSystemResize(Qt::BottomEdge | Qt::RightEdge)) {
                return;
            }
        }
    }
    QSizeGrip::mousePressEvent(event);
}

void CornerSizeGrip::paintEvent(QPaintEvent *event) {
    Q_UNUSED(event);
    const double opacity = effectiveOpacity();
    if (opacity <= 0.0) {
        return;
    }
    QPainter p(this);
    widgets::paintResizeCornerArc(p, QRectF(rect()), QColor(255, 255, 255), opacity);
}

// ---- NotesListWindow ----

NotesListWindow::NotesListWindow(LiveNoteLookup liveNoteLookup, QWidget *parent)
    : QWidget(parent, Qt::FramelessWindowHint | Qt::Window),
      m_liveNoteLookup(std::move(liveNoteLookup)) {
    setObjectName(QStringLiteral("notesListWindow"));
    setWindowTitle(QStringLiteral("Sticky Notes"));
    setAttribute(Qt::WA_TranslucentBackground, true);
    theme::pinPalette(this);

    setupUi();
    m_searchDebounce = new QTimer(this);
    m_searchDebounce->setSingleShot(true);
    m_searchDebounce->setInterval(config::kNotesListSearchDebounceMs);
    connect(m_searchDebounce, &QTimer::timeout, this, &NotesListWindow::filterCards);

    setMinimumSize(kMinWidth, kMinHeight);
    restoreGeometryFromSettings();
    setupShortcuts();
}

void NotesListWindow::setupUi() {
    m_outerLayout = new QVBoxLayout(this);
    m_outerLayout->setContentsMargins(kShadowGutter, kShadowGutter, kShadowGutter, kShadowGutter);

    m_container = new QFrame(this);
    m_container->setObjectName(QStringLiteral("notesListContainer"));
    m_container->setStyleSheet(QStringLiteral(
        "QFrame#notesListContainer {"
        "  background-color: #1e1e1e;"
        "  border: 1px solid #333333;"
        "  border-radius: 8px;"
        "}"));

    m_containerLayout = new QVBoxLayout(m_container);
    m_containerLayout->setContentsMargins(kSidePadding, 12, 0, 14);
    m_containerLayout->setSpacing(10);

    // 1. Top action bar
    m_topBarLayout = new QHBoxLayout();
    m_topBarLayout->setContentsMargins(0, 0, kSidePadding, 0);
    m_topBarLayout->setSpacing(6);

    auto *addBtn = new widgets::FloatingButton(
        {},
        widgets::FloatingButton::Tone::TitleBar,
        false,
        true,
        {},
        QStringLiteral("New note (Ctrl+N)"),
        {},
        {},
        std::nullopt,
        std::nullopt,
        false,
        this);
    addBtn->setIcon(utils::createPlusIcon(QStringLiteral("#ffffff"), 18));
    connect(addBtn, &QPushButton::clicked, this, &NotesListWindow::newNoteRequested);
    m_addBtn = addBtn;
    m_topBarLayout->addWidget(addBtn);

    m_topBarLayout->addStretch(1);

    auto *settingsBtn = new widgets::FloatingButton(
        {},
        widgets::FloatingButton::Tone::TitleBar,
        false,
        true,
        {},
        QStringLiteral("Settings"),
        {},
        {},
        std::nullopt,
        std::nullopt,
        false,
        this);
    settingsBtn->setIcon(utils::createGearIcon(QStringLiteral("#ffffff"), 18));
    connect(settingsBtn, &QPushButton::clicked, this, &NotesListWindow::settingsRequested);
    m_settingsBtn = settingsBtn;
    m_topBarLayout->addWidget(settingsBtn);

    auto *closeBtn = new widgets::FloatingButton(
        {},
        widgets::FloatingButton::Tone::Close,
        false,
        true,
        {},
        QStringLiteral("Close (Esc)"),
        {},
        {},
        std::nullopt,
        std::nullopt,
        false,
        this);
    closeBtn->setIcon(utils::createCloseIcon(QStringLiteral("#ffffff"), 16));
    connect(closeBtn, &QPushButton::clicked, this, &QWidget::close);
    m_closeBtn = closeBtn;
    m_topBarLayout->addWidget(closeBtn);

    const std::array<widgets::FloatingButton *, 3> topBtns = {addBtn, settingsBtn, closeBtn};
    widgets::FloatingButton::applyThemeToAll(topBtns, QStringLiteral("#ffffff"), true);
    m_containerLayout->addLayout(m_topBarLayout);

    // 2. Header label
    m_headerLabel = new QLabel(QStringLiteral("Sticky Notes"), m_container);
    m_headerLabel->setObjectName(QStringLiteral("notesListHeader"));
    stylePaletteLabel(m_headerLabel, QColor(QStringLiteral("#ffffff")), 19.0, QFont::Bold);
    auto *headerRow = new QHBoxLayout();
    headerRow->setContentsMargins(0, 0, kSidePadding, 0);
    headerRow->addWidget(m_headerLabel);
    m_containerLayout->addLayout(headerRow);

    // 3. Search input
    m_searchInput = new QLineEdit(m_container);
    m_searchInput->setObjectName(QStringLiteral("notesSearchInput"));
    m_searchInput->setPlaceholderText(QStringLiteral("Search..."));
    m_searchInput->setFixedHeight(34);
    m_searchInput->setStyleSheet(
        QStringLiteral(
            "QLineEdit#notesSearchInput {"
            "  background-color: #2b2b2b;"
            "  color: #ffffff;"
            "  border: 1px solid #383838;"
            "  border-radius: 6px;"
            "  padding-left: 12px;"
            "  padding-right: 32px;"
            "  font-size: 10pt;"
            "}"
            "QLineEdit#notesSearchInput:hover {"
            "  border-color: #4a4a4a;"
            "}"
            "QLineEdit#notesSearchInput[%1=\"true\"]:focus {"
            "  border: 1px solid %2;"
            "  background-color: #333333;"
            "}"
            "QLineEdit#notesSearchInput[%1=\"true\"]:focus:hover {"
            "  border-color: %3;"
            "}")
            .arg(
                QLatin1String(focus_ring::kKeyboardFocusProperty),
                QLatin1String(theme::kFocusRingColor),
                QLatin1String(theme::kFocusRingHoverColor)));
    m_searchInput->addAction(
        utils::createSearchIcon(QStringLiteral("#888888"), 16), QLineEdit::TrailingPosition);
    widgets::installLineEditContextMenu(m_searchInput);
    connect(m_searchInput, &QLineEdit::textChanged, this, &NotesListWindow::onSearchChanged);
    auto *searchRow = new QHBoxLayout();
    searchRow->setContentsMargins(0, 0, kSidePadding, 0);
    searchRow->addWidget(m_searchInput);
    m_containerLayout->addLayout(searchRow);

    // 4. Scroll area
    m_scrollArea = new QScrollArea(m_container);
    m_scrollArea->setObjectName(QStringLiteral("notesListScroll"));
    m_scrollArea->setWidgetResizable(true);
    m_scrollArea->setFrameShape(QFrame::NoFrame);
    m_scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scrollArea->setStyleSheet(QStringLiteral(
        "QScrollArea#notesListScroll { background-color: transparent; border: none; }"));
    m_scrollArea->verticalScrollBar()->setObjectName(QStringLiteral("notesListScrollBar"));
    m_scrollArea->verticalScrollBar()->setStyleSheet(
        QStringLiteral(
            "QScrollBar#notesListScrollBar:vertical {"
            "  background: transparent;"
            "  width: %1px;"
            "  margin: 0;"
            "}"
            "QScrollBar#notesListScrollBar::handle:vertical {"
            "  background: #444444;"
            "  min-height: 20px;"
            "  border-radius: 3px;"
            "}"
            "QScrollBar#notesListScrollBar::handle:vertical:hover {"
            "  background: #666666;"
            "}"
            "QScrollBar#notesListScrollBar::add-line:vertical,"
            "QScrollBar#notesListScrollBar::sub-line:vertical {"
            "  height: 0px;"
            "}")
            .arg(kScrollBarWidth));

    m_cardsContainer = new QWidget(m_scrollArea);
    m_cardsContainer->setObjectName(QStringLiteral("cardsContainer"));
    m_cardsContainer->setMinimumWidth(0);
    m_cardsContainer->setStyleSheet(
        QStringLiteral("QWidget#cardsContainer { background-color: transparent; }"));
    m_cardsLayout = new QVBoxLayout(m_cardsContainer);
    m_cardsLayout->setContentsMargins(0, 6, kSidePadding - kScrollBarOuterGap, 6);
    m_cardsLayout->setSpacing(10);

    m_loadMoreBtn = new QPushButton(QStringLiteral("Show more notes"), m_cardsContainer);
    m_loadMoreBtn->setObjectName(QStringLiteral("showMoreNotesBtn"));
    m_loadMoreBtn->setCursor(Qt::PointingHandCursor);
    m_loadMoreBtn->setStyleSheet(QStringLiteral(
        "QPushButton#showMoreNotesBtn {"
        "  color: #9cc9ff;"
        "  background: transparent;"
        "  border: none;"
        "  padding: 8px;"
        "}"
        "QPushButton#showMoreNotesBtn:hover {"
        "  color: #d8ebff;"
        "}"));
    connect(m_loadMoreBtn, &QPushButton::clicked, this, &NotesListWindow::showMoreCards);
    m_loadMoreBtn->hide();
    m_cardsLayout->addWidget(m_loadMoreBtn);
    m_cardsLayout->addStretch(1);

    m_scrollArea->setWidget(m_cardsContainer);
    connect(
        m_scrollArea->verticalScrollBar(),
        &QScrollBar::rangeChanged,
        this,
        [this](int, int) { syncCardsRightMargin(); });
    m_scrollArea->verticalScrollBar()->installEventFilter(this);
    m_scrollArea->viewport()->installEventFilter(this);
    auto *scrollRow = new QHBoxLayout();
    scrollRow->setContentsMargins(0, 0, kScrollBarOuterGap, 0);
    scrollRow->addWidget(m_scrollArea);
    m_containerLayout->addLayout(scrollRow, 1);

    // Empty state label
    m_emptyLabel = new QLabel(QStringLiteral("No notes found"), m_container);
    m_emptyLabel->setObjectName(QStringLiteral("notesListEmptyLabel"));
    m_emptyLabel->setAlignment(Qt::AlignCenter);
    m_emptyLabel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    stylePaletteLabel(m_emptyLabel, QColor(QStringLiteral("#777777")), 11.0);
    m_emptyLabel->setContentsMargins(0, 40, kSidePadding, 40);
    m_emptyLabel->hide();
    m_containerLayout->addWidget(m_emptyLabel, 1);

    // 5. Corner size grip pinned directly to container's bottom-right corner
    m_sizeGrip = new CornerSizeGrip(m_container);
    m_sizeGrip->raise();

    m_outerLayout->addWidget(m_container);
}

void NotesListWindow::setupShortcuts() {
    auto *newShortcut = new QShortcut(
        QKeySequence(config::shortcut(QStringLiteral("new_note"))), this);
    connect(newShortcut, &QShortcut::activated, this, &NotesListWindow::newNoteRequested);

    auto *findShortcut = new QShortcut(
        QKeySequence(config::shortcut(QStringLiteral("find"))), this);
    connect(findShortcut, &QShortcut::activated, this, &NotesListWindow::focusSearch);

    auto *escShortcut = new QShortcut(QKeySequence(QStringLiteral("Esc")), this);
    connect(escShortcut, &QShortcut::activated, this, &NotesListWindow::handleEsc);
}

void NotesListWindow::focusSearch() {
    m_searchInput->setFocus(Qt::ShortcutFocusReason);
    m_searchInput->selectAll();
}

void NotesListWindow::handleEsc() {
    if (!m_searchInput->text().isEmpty()) {
        m_searchInput->clear();
    } else {
        close();
    }
}

void NotesListWindow::adjustWindowGeometry(bool preservePosition) {
    const bool hasPos = testAttribute(Qt::WA_Moved) || x() != 0 || y() != 0;
    QScreen *scr = nullptr;
    if (preservePosition && (isVisible() || hasPos)) {
        scr = utils::screenForRect(geometry(), screen());
    } else {
        scr = screen() ? screen() : QApplication::primaryScreen();
    }

    int availX = 0;
    int availY = 0;
    int availW = 1440;
    int availH = 810;
    if (scr) {
        const QRect avail = utils::availableScreenGeometry(scr);
        availX = avail.x();
        availY = avail.y();
        availW = avail.width();
        availH = avail.height();
    }

    const int targetW = std::max(kMinWidth, static_cast<int>(availW * 0.25));
    const int chromeH =
        m_outerLayout->contentsMargins().top() +
        m_outerLayout->contentsMargins().bottom() +
        m_containerLayout->contentsMargins().top() +
        m_containerLayout->contentsMargins().bottom() +
        m_topBarLayout->sizeHint().height() +
        m_headerLabel->sizeHint().height() +
        m_searchInput->sizeHint().height() +
        m_containerLayout->spacing() * 3;

    QList<NoteCardWidget *> visibleCards;
    for (NoteCardWidget *card : m_cards) {
        if (!card->isHidden()) {
            visibleCards.append(card);
        }
    }

    int contentH = 0;
    if (visibleCards.isEmpty()) {
        contentH = std::max(70, m_emptyLabel->sizeHint().height());
    } else {
        int cardsTotal = 0;
        for (NoteCardWidget *card : visibleCards) {
            cardsTotal += card->sizeHint().height();
        }
        cardsTotal += m_cardsLayout->spacing() * std::max(0, static_cast<int>(visibleCards.size()) - 1);
        const int cardsMargins =
            m_cardsLayout->contentsMargins().top() + m_cardsLayout->contentsMargins().bottom();
        contentH = cardsTotal + cardsMargins;
    }

    const int totalH = chromeH + contentH;
    const int minH = std::min(kMinHeight, availH);
    const int maxH = availH;
    const int targetH = std::min(maxH, std::max(minH, totalH));

    if (preservePosition && (isVisible() || hasPos)) {
        const QPoint currPos = pos();
        const int nx = std::max(availX, std::min(currPos.x(), availX + availW - targetW));
        const int ny = (targetH >= maxH)
                           ? availY
                           : std::max(availY, std::min(currPos.y(), availY + availH - targetH));
        setGeometry(nx, ny, targetW, targetH);
    } else {
        const int nx = availX + (availW - targetW) / 2;
        const int ny = (targetH >= maxH) ? availY : availY + (availH - targetH) / 2;
        setGeometry(nx, ny, targetW, targetH);
    }
}

void NotesListWindow::restoreGeometryFromSettings() {
    const auto settings = appSettings();
    const QByteArray geo = settings->value(QStringLiteral("notes_list_window_geometry")).toByteArray();
    if (!geo.isEmpty()) {
        utils::restoreFramelessGeometry(this, geo, kMinWidth, kMinHeight);
    }
    adjustWindowGeometry(true);
}

bool NotesListWindow::eventFilter(QObject *obj, QEvent *event) {
    if (m_scrollArea &&
        (obj == m_scrollArea->verticalScrollBar() || obj == m_scrollArea->viewport())) {
        switch (event->type()) {
        case QEvent::Show:
        case QEvent::Hide:
        case QEvent::Resize:
            syncCardsRightMargin();
            break;
        default:
            break;
        }
    }
    return QWidget::eventFilter(obj, event);
}

void NotesListWindow::syncCardsRightMargin() {
    if (!m_scrollArea || !m_cardsLayout) {
        return;
    }
    QScrollBar *vbar = m_scrollArea->verticalScrollBar();
    const bool vbarNeeded = vbar && (vbar->maximum() > vbar->minimum());
    int sbTaken = 0;
    if (vbarNeeded) {
        const int areaW = m_scrollArea->width();
        const int vpW = m_scrollArea->viewport() ? m_scrollArea->viewport()->width() : 0;
        if (areaW > 0 && vpW > 0 && areaW > vpW) {
            sbTaken = areaW - vpW;
        } else {
            const int spacing =
                m_scrollArea->style()
                    ? std::max(0, m_scrollArea->style()->pixelMetric(
                                      QStyle::PM_ScrollView_ScrollBarSpacing, nullptr, m_scrollArea))
                    : 0;
            sbTaken = kScrollBarWidth + spacing;
        }
    }
    const int rightMargin = std::max(0, kSidePadding - kScrollBarOuterGap - sbTaken);
    const QMargins margins = m_cardsLayout->contentsMargins();
    if (margins.right() != rightMargin) {
        m_cardsLayout->setContentsMargins(0, 6, rightMargin, 6);
    }
}

void NotesListWindow::showEvent(QShowEvent *event) {
    QWidget::showEvent(event);
    shadow::roundedShadowPatch(
        devicePixelRatioF(),
        kShadowBlur,
        kShadowOffsetY,
        kShadowAlpha,
        kShadowGutter,
        kShadowRadius);
    if (m_sizeGrip) {
        m_sizeGrip->setWindowActive(true);
    }
    adjustWindowGeometry(true);
    syncCardsRightMargin();
}

void NotesListWindow::changeEvent(QEvent *event) {
    QWidget::changeEvent(event);
    if (event->type() == QEvent::ActivationChange && m_sizeGrip) {
        m_sizeGrip->setWindowActive(isActiveWindow());
    }
}

void NotesListWindow::paintEvent(QPaintEvent *event) {
    Q_UNUSED(event);
    if (!m_container || !m_container->isVisible()) {
        return;
    }
    QPainter p(this);
    shadow::paintRoundedShadow(
        p,
        m_container->geometry(),
        devicePixelRatioF(),
        kShadowBlur,
        kShadowOffsetY,
        kShadowAlpha,
        kShadowGutter,
        kShadowRadius);
}

void NotesListWindow::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    if (m_sizeGrip && m_container) {
        m_sizeGrip->move(
            m_container->width() - m_sizeGrip->width(),
            m_container->height() - m_sizeGrip->height());
        m_sizeGrip->raise();
    }
    syncCardsRightMargin();
}

void NotesListWindow::closeEvent(QCloseEvent *event) {
    const auto settings = appSettings();
    settings->setValue(QStringLiteral("notes_list_window_geometry"), saveGeometry());
    settings->sync();
    QWidget::closeEvent(event);
}

void NotesListWindow::mousePressEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton && event->position().y() <= 100.0) {
        if (QWindow *wh = windowHandle(); wh && wh->startSystemMove()) {
            return;
        }
        m_isDragging = true;
        m_dragStartPos = event->globalPosition().toPoint() - pos();
    }
    QWidget::mousePressEvent(event);
}

void NotesListWindow::mouseMoveEvent(QMouseEvent *event) {
    if (m_isDragging && (event->buttons() & Qt::LeftButton)) {
        move(event->globalPosition().toPoint() - m_dragStartPos);
    }
    QWidget::mouseMoveEvent(event);
}

void NotesListWindow::mouseReleaseEvent(QMouseEvent *event) {
    m_isDragging = false;
    QWidget::mouseReleaseEvent(event);
}

void NotesListWindow::present() {
    refreshNotes();
    show();
    raise();
    activateWindow();
}

void NotesListWindow::setSearchText(const QString &text) {
    m_searchInput->setText(text);
}

void NotesListWindow::filterNow() {
    m_searchDebounce->stop();
    filterCards();
}

int NotesListWindow::visibleCardCount() const {
    int count = 0;
    for (const NoteCardWidget *card : m_cards) {
        if (!card->isHidden()) {
            ++count;
        }
    }
    return count;
}

void NotesListWindow::updateNoteOpenState(const QString &noteId, bool isOpen) {
    for (NoteItem &item : m_notesData) {
        if (item.record.id == noteId) {
            item.record.isOpen = isOpen;
            break;
        }
    }
    if (NoteCardWidget *card = m_cardById.value(noteId, nullptr)) {
        card->setOpen(isOpen);
    }
}

void NotesListWindow::refreshNotes(const QString &closedNoteId) {
    const QList<storage::NoteRecord> records = storage::getDb()->getAllNotes();
    const bool hasLookup = static_cast<bool>(m_liveNoteLookup);
    const QHash<QString, NoteLiveSummary> liveNotes =
        hasLookup ? m_liveNoteLookup() : QHash<QString, NoteLiveSummary>{};

    m_notesData.clear();
    m_notesData.reserve(records.size());
    for (storage::NoteRecord rec : records) {
        if (!closedNoteId.isEmpty() && rec.id == closedNoteId) {
            rec.isOpen = false;
        } else if (hasLookup) {
            auto it = liveNotes.constFind(rec.id);
            if (it != liveNotes.constEnd()) {
                rec.title = it->title;
                rec.theme = it->theme;
                rec.lastEdited = it->lastEdited;
                rec.isOpen = it->isOpenVisible;
            } else {
                rec.isOpen = false;
            }
        }
        NoteItem item;
        item.record = std::move(rec);
        m_notesData.append(std::move(item));
    }

    m_renderLimit = config::kNotesListCardPageSize;
    filterCards();
}

void NotesListWindow::refreshNote(const QString &noteId) {
    const std::optional<storage::NoteRecord> fetched = storage::getDb()->getNote(noteId);
    if (!fetched.has_value()) {
        refreshNotes();
        return;
    }

    storage::NoteRecord rec = *fetched;
    if (m_liveNoteLookup) {
        const QHash<QString, NoteLiveSummary> liveNotes = m_liveNoteLookup();
        if (auto it = liveNotes.constFind(noteId); it != liveNotes.constEnd()) {
            rec.title = it->title;
            rec.theme = it->theme;
            rec.lastEdited = it->lastEdited;
            rec.isOpen = it->isOpenVisible;
        } else {
            rec.isOpen = false;
        }
    }

    NoteItem updated;
    updated.record = std::move(rec);

    bool found = false;
    for (NoteItem &existing : m_notesData) {
        if (existing.record.id == noteId) {
            existing = std::move(updated);
            found = true;
            break;
        }
    }
    if (!found) {
        m_notesData.append(std::move(updated));
    }

    std::stable_sort(
        m_notesData.begin(), m_notesData.end(), [](const NoteItem &a, const NoteItem &b) {
            return a.record.lastEdited.value_or(QString()) >
                   b.record.lastEdited.value_or(QString());
        });
    filterCards();
}

void NotesListWindow::onSearchChanged(const QString &) {
    m_renderLimit = config::kNotesListCardPageSize;
    if (m_notesData.size() >= config::kNotesListSearchDebounceThreshold) {
        m_searchDebounce->start();
    } else {
        filterCards();
    }
}

void NotesListWindow::showMoreCards() {
    m_renderLimit += config::kNotesListCardPageSize;
    filterCards();
}

void NotesListWindow::syncCards(const QList<NoteItem *> &items) {
    QSet<QString> wantedIds;
    wantedIds.reserve(items.size());
    for (NoteItem *item : items) {
        wantedIds.insert(item->record.id);
    }

    const QList<QString> existingIds = m_cardById.keys();
    for (const QString &noteId : existingIds) {
        if (!wantedIds.contains(noteId)) {
            NoteCardWidget *card = m_cardById.take(noteId);
            m_cardsLayout->removeWidget(card);
            card->setParent(nullptr);
            card->deleteLater();
        }
    }

    QList<NoteCardWidget *> ordered;
    ordered.reserve(items.size());
    for (int i = 0; i < items.size(); ++i) {
        NoteItem *item = items.at(i);
        if (!item->hasPreview) {
            item->preview = getPlainSnippet(item->record.content);
            item->hasPreview = true;
        }
        NoteCardWidget *card = m_cardById.value(item->record.id, nullptr);
        if (!card) {
            card = new NoteCardWidget(item->record, m_cardsContainer);
            card->updateNoteData(item->record, item->preview);
            connect(card, &NoteCardWidget::openRequested, this, [this](const QString &nid) {
                updateNoteOpenState(nid, true);
                emit noteOpenRequested(nid);
            });
            connect(
                card,
                &NoteCardWidget::deleteRequested,
                this,
                &NotesListWindow::onCardDeleteTriggered);
            m_cardById.insert(item->record.id, card);
        } else {
            card->updateNoteData(item->record, item->preview);
            m_cardsLayout->removeWidget(card);
        }
        m_cardsLayout->insertWidget(i, card);
        card->show();
        ordered.append(card);
    }
    m_cards = ordered;
}

void NotesListWindow::filterCards() {
    const QString query = m_searchInput->text().trimmed();
    QList<NoteItem *> matched;
    if (!query.isEmpty()) {
        for (NoteItem &item : m_notesData) {
            const QString title = item.record.title.value_or(QString());
            if (title.contains(query, Qt::CaseInsensitive)) {
                matched.append(&item);
                continue;
            }
            if (!item.hasSearchText) {
                item.searchText = getPlainSnippet(item.record.content, 1000);
                item.hasSearchText = true;
            }
            if (item.searchText.contains(query, Qt::CaseInsensitive)) {
                matched.append(&item);
            }
        }
    } else {
        matched.reserve(m_notesData.size());
        for (NoteItem &item : m_notesData) {
            matched.append(&item);
        }
    }

    const bool pagedLibrary = m_notesData.size() > config::kNotesListCardPageSize;
    int visibleCount = 0;
    int hiddenCount = 0;
    if (pagedLibrary) {
        const qsizetype limit = std::min<qsizetype>(m_renderLimit, matched.size());
        QList<NoteItem *> rendered = matched.mid(0, limit);
        syncCards(rendered);
        visibleCount = static_cast<int>(rendered.size());
        hiddenCount = static_cast<int>(matched.size()) - visibleCount;
    } else {
        QList<NoteItem *> allItems;
        allItems.reserve(m_notesData.size());
        for (NoteItem &item : m_notesData) {
            allItems.append(&item);
        }
        syncCards(allItems);
        QSet<QString> matchedIds;
        matchedIds.reserve(matched.size());
        for (NoteItem *item : matched) {
            matchedIds.insert(item->record.id);
        }
        for (NoteCardWidget *card : m_cards) {
            card->setVisible(matchedIds.contains(card->noteId()));
        }
        visibleCount = static_cast<int>(matched.size());
        hiddenCount = 0;
    }

    m_loadMoreBtn->setVisible(hiddenCount > 0);
    if (hiddenCount > 0) {
        m_loadMoreBtn->setText(
            QStringLiteral("Show %1 more notes")
                .arg(std::min(hiddenCount, config::kNotesListCardPageSize)));
    }

    if (visibleCount == 0) {
        if (m_notesData.isEmpty()) {
            m_emptyLabel->setText(
                QStringLiteral("No notes yet\nClick + to create your first sticky note"));
        } else {
            m_emptyLabel->setText(QStringLiteral("No notes match your search"));
        }
        m_emptyLabel->show();
        m_scrollArea->hide();
    } else {
        m_emptyLabel->hide();
        m_scrollArea->show();
    }

    adjustWindowGeometry(true);
    syncCardsRightMargin();
}

void NotesListWindow::onCardDeleteTriggered(const QString &noteId) {
    if (confirmDeleteNote(noteId)) {
        emit noteDeleteRequested(noteId);
    }
}

bool NotesListWindow::confirmDeleteNote(const QString &noteId) {
    if (m_deleteConfirmCallback) {
        return m_deleteConfirmCallback(noteId);
    }
    QMessageBox msg(this);
    msg.setObjectName(QStringLiteral("deleteNoteDialog"));
    theme::pinPalette(&msg);
    msg.setWindowTitle(QStringLiteral("Delete Note"));
    msg.setText(QStringLiteral("Are you sure you want to delete this note?"));
    msg.setIconPixmap(utils::iconPixmap(
        QStringLiteral("alert-triangle"),
        QStringLiteral("#f5b942"),
        28,
        0.0,
        devicePixelRatioF()));
    msg.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
    msg.setDefaultButton(QMessageBox::No);
    msg.setStyleSheet(QStringLiteral(
        "QMessageBox#deleteNoteDialog {"
        "  background-color: #2b2b2b;"
        "  color: #ffffff;"
        "}"
        "QMessageBox#deleteNoteDialog QPushButton {"
        "  background-color: #3d3d3d;"
        "  color: #ffffff;"
        "  border: 1px solid #505050;"
        "  border-radius: 4px;"
        "  padding: 6px 16px;"
        "  min-width: 60px;"
        "}"
        "QMessageBox#deleteNoteDialog QPushButton:hover {"
        "  background-color: #4a4a4a;"
        "}"));
    return msg.exec() == QMessageBox::Yes;
}

}  // namespace washi
