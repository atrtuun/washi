#include "note_window.h"

#include "app_identity.h"
#include "collapsed_circle.h"
#include "decorator_manager.h"
#include "focus_ring.h"
#include "note_decorator.h"
#include "note_widgets.h"
#include "qt_compat.h"
#include "richtext.h"
#include "shadow.h"
#include "storage.h"
#include "text_edit.h"
#include "theme.h"
#include "utils.h"
#include "widgets.h"
#include "xwm.h"

#include <QAbstractButton>
#include <QAbstractSlider>
#include <QApplication>
#include <QCloseEvent>
#include <QColor>
#include <QCursor>
#include <QDateTime>
#include <QFont>
#include <QGuiApplication>
#include <QHideEvent>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLineEdit>
#include <QMouseEvent>
#include <QMoveEvent>
#include <QPainter>
#include <QPaintEvent>
#include <QRegularExpression>
#include <QResizeEvent>
#include <QScreen>
#include <QShowEvent>
#include <QSizePolicy>
#include <QTextBlock>
#include <QTextBlockFormat>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextEdit>
#include <QTextList>
#include <QTextListFormat>
#include <QUuid>
#include <QVBoxLayout>
#include <QWindow>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <mutex>
#include <unordered_map>
#include <utility>

namespace washi {

namespace {

constexpr int kDprRefreshDebounceMs = 100;
constexpr int kInitialPlacementFallbackMs = 100;

std::mutex g_factoryMutex;
StickyNote::DecoratorPickerFactory g_decoratorPickerFactory;

struct NoteThemeTokens {
    bool isDark = false;
    QString btnColor;
    QString hoverOverlay;
    QString thumb;
    QString thumbHover;
    QString thumbPressed;
    QString toolbarInactiveColor;
    QString toolbarActiveColor;
    QString sepColor;
    QString bgQss;
    QString textQss;
};

struct TokenKey {
    QString bg;
    QString titleBg;
    QString textColor;
    bool operator==(const TokenKey &other) const noexcept = default;
};

struct TokenKeyHash {
    std::size_t operator()(const TokenKey &k) const noexcept {
        return qHashMulti(0, k.bg, k.titleBg, k.textColor);
    }
};

const NoteThemeTokens &noteThemeTokens(
    const QString &bg, const QString &titleBg, const QString &textColor) {
    static std::mutex cacheMutex;
    static std::unordered_map<TokenKey, NoteThemeTokens, TokenKeyHash> cache;

    const TokenKey key{bg, titleBg, textColor};
    std::lock_guard<std::mutex> lock(cacheMutex);
    if (const auto it = cache.find(key); it != cache.end()) {
        return it->second;
    }
    if (cache.size() >= 64) {
        cache.clear();
    }

    const bool isDark = utils::isDarkColor(bg);
    const QString btnColor = isDark ? QStringLiteral("#cccccc") : QStringLiteral("#555555");
    const QString hoverOverlay = isDark
                                     ? QStringLiteral("rgba(255, 255, 255, 0.18)")
                                     : QStringLiteral("rgba(0, 0, 0, 0.12)");
    const QString thumb = isDark
                                  ? QStringLiteral("rgba(255, 255, 255, 0.22)")
                                  : QStringLiteral("rgba(0, 0, 0, 0.18)");
    const QString thumbHover = isDark
                                       ? QStringLiteral("rgba(255, 255, 255, 0.35)")
                                       : QStringLiteral("rgba(0, 0, 0, 0.30)");
    const QString thumbPressed = isDark
                                         ? QStringLiteral("rgba(255, 255, 255, 0.45)")
                                         : QStringLiteral("rgba(0, 0, 0, 0.40)");

    const QString bgQss = QStringLiteral(
                              "QWidget#noteBackground {"
                              "  background-color: %1;"
                              "  border-radius: %2px;"
                              "}")
                              .arg(bg)
                              .arg(config::kCornerRadiusPx);

    const QString textQss = QStringLiteral(
                                "QTextEdit#noteBody {"
                                "  background-color: transparent;"
                                "  color: %1;"
                                "  border: none;"
                                "  padding: 10px 10px 8px 10px;"
                                "}")
                                .arg(textColor);

    const QString toolbarInactive = isDark ? QStringLiteral("#888888") : QStringLiteral("#757575");
    const QString toolbarActive = isDark ? QStringLiteral("#ffffff") : QStringLiteral("#111111");

    const QColor cBg(bg);
    const QColor cTitle(titleBg);
    const QColor blended(
        static_cast<int>(std::lround(cBg.red() * 0.5 + cTitle.red() * 0.5)),
        static_cast<int>(std::lround(cBg.green() * 0.5 + cTitle.green() * 0.5)),
        static_cast<int>(std::lround(cBg.blue() * 0.5 + cTitle.blue() * 0.5)));

    NoteThemeTokens tokens{
        isDark,
        btnColor,
        hoverOverlay,
        thumb,
        thumbHover,
        thumbPressed,
        toolbarInactive,
        toolbarActive,
        blended.name(),
        bgQss,
        textQss,
    };
    auto [inserted, ok] = cache.emplace(key, std::move(tokens));
    Q_UNUSED(ok);
    return inserted->second;
}

QFont noteFont(int pointSize) {
    static std::mutex fontMutex;
    static std::unordered_map<int, QFont> cache;
    std::lock_guard<std::mutex> lock(fontMutex);
    if (const auto it = cache.find(pointSize); it != cache.end()) {
        return QFont(it->second);
    }
    if (cache.size() >= 32) {
        cache.clear();
    }
    QFont font;
    font.setFamilies(config::fontFamilies());
    font.setPointSize(pointSize);
    auto [inserted, ok] = cache.emplace(pointSize, std::move(font));
    Q_UNUSED(ok);
    return QFont(inserted->second);
}

bool hasAppIdentity() {
    auto *app = QCoreApplication::instance();
    return app && app->property(kIdentityInitializedProperty).toBool() &&
           !app->organizationName().isEmpty() && !app->applicationName().isEmpty();
}

bool readSettingBool(const char *key, bool fallback) {
    if (!hasAppIdentity()) {
        return fallback;
    }
    return appSettings()->value(QString::fromLatin1(key), fallback).toBool();
}

int readSettingInt(const char *key, int fallback) {
    if (!hasAppIdentity()) {
        return fallback;
    }
    return appSettings()->value(QString::fromLatin1(key), fallback).toInt();
}

QString newUuid() {
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

QString nowIso() {
    return QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
}

QString normalizeDecorator(const QString &val) {
    if (val.isEmpty() || val == QLatin1String("none") || val == QLatin1String("off")) {
        return QStringLiteral("none");
    }
    const QString norm = decorators::normalizeDecoratorId(val);
    if (norm != QLatin1String("none") &&
        decorators::getDecoratorImagePath(norm).isEmpty()) {
        return QStringLiteral("none");
    }
    return norm;
}

QString normalizeCircleAnchor(const QString &anchor) {
    if (config::collapsedCircleAnchors().contains(anchor)) {
        return anchor;
    }
    return QString::fromLatin1(config::kDefaultCollapsedCircleAnchor);
}

std::pair<QString, QString> splitCircleAnchor(const QString &anchor) {
    const QString norm = normalizeCircleAnchor(anchor);
    const qsizetype sep = norm.indexOf(QLatin1Char('_'));
    if (sep < 0) {
        return {QStringLiteral("top"), QStringLiteral("right")};
    }
    return {norm.left(sep), norm.mid(sep + 1)};
}

bool pickAxisDirection(
    bool fitsFirst,
    bool fitsSecond,
    bool preferFirst,
    int spaceFirst,
    int spaceSecond) {
    if (fitsFirst && fitsSecond) {
        return preferFirst;
    }
    if (fitsFirst) {
        return true;
    }
    if (fitsSecond) {
        return false;
    }
    return spaceFirst >= spaceSecond;
}

QSize clampedExpandedSize(const QSize &size, const QRect &available) {
    const int w = std::min(std::max(config::kMinNoteWidth, size.width()), available.width());
    const int h = std::min(std::max(config::kMinNoteHeight, size.height()), available.height());
    return {w, h};
}

QString unescapeBasicHtmlEntities(QString text) {
    if (!text.contains(QLatin1Char('&'))) {
        return text;
    }
    static const QRegularExpression kNumericEntityRe(
        QStringLiteral(R"(&#(\d+);|&#[xX]([0-9a-fA-F]+);)"));
    QRegularExpressionMatchIterator it = kNumericEntityRe.globalMatch(text);
    QList<std::tuple<qsizetype, qsizetype, QString>> replacements;
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        bool ok = false;
        char32_t cp = 0;
        if (!m.captured(1).isEmpty()) {
            cp = m.captured(1).toUInt(&ok, 10);
        } else {
            cp = m.captured(2).toUInt(&ok, 16);
        }
        if (ok && cp > 0 && cp <= 0x10FFFF) {
            replacements.append({m.capturedStart(), m.capturedLength(), QString::fromUcs4(&cp, 1)});
        }
    }
    for (qsizetype i = replacements.size() - 1; i >= 0; --i) {
        const auto &[start, len, rep] = replacements.at(i);
        text.replace(start, len, rep);
    }
    text.replace(QLatin1String("&nbsp;"), QLatin1String(" "));
    text.replace(QLatin1String("&lt;"), QLatin1String("<"));
    text.replace(QLatin1String("&gt;"), QLatin1String(">"));
    text.replace(QLatin1String("&quot;"), QLatin1String("\""));
    text.replace(QLatin1String("&#39;"), QLatin1String("'"));
    text.replace(QLatin1String("&apos;"), QLatin1String("'"));
    text.replace(QLatin1String("&amp;"), QLatin1String("&"));
    return text;
}

Qt::CursorShape cursorForZone(int zone) {
    switch (zone) {
    case 5:  // ZoneS
        return Qt::SizeVerCursor;
    case 3:  // ZoneE
        return Qt::SizeHorCursor;
    case 4:  // ZoneSE
        return Qt::SizeFDiagCursor;
    default:
        return Qt::ArrowCursor;
    }
}

Qt::Edges edgesForZone(int zone) {
    switch (zone) {
    case 5:  // ZoneS
        return Qt::BottomEdge;
    case 3:  // ZoneE
        return Qt::RightEdge;
    case 4:  // ZoneSE
        return Qt::BottomEdge | Qt::RightEdge;
    default:
        return Qt::Edges{};
    }
}

void prewarmExpandedShadow(double dpr) {
    const auto &prof = config::kShadowBodyExpanded;
    (void)shadow::roundedShadowPatch(
        dpr, prof.blur, prof.offsetY, prof.alpha, config::kShadowGutter, config::kCornerRadiusPx);
}

QTextListFormat newListFormat() {
    QTextListFormat fmt;
    fmt.setIndent(1);
    richtext::hideNativeListMarker(fmt);
    return fmt;
}

}  // namespace

QString plainTextFromContent(const QString &content) {
    if (content.isEmpty()) {
        return {};
    }
    if (!content.trimmed().startsWith(QLatin1Char('<'))) {
        return content;
    }
    static const QRegularExpression kHeadOrStyleRe(
        QStringLiteral(R"(<(head|style)\b[^>]*>.*?</\1>)"),
        QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression kBreakRe(
        QStringLiteral(R"(</(?:p|div|li|h[1-6]|tr|blockquote)\b[^>]*>|<br\s*/?>)"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression kTagRe(QStringLiteral(R"(<[^>]+>)"));

    QString text = content;
    text.replace(kHeadOrStyleRe, QString());
    text.replace(kBreakRe, QStringLiteral("\n"));
    text.replace(kTagRe, QString());
    text = unescapeBasicHtmlEntities(std::move(text));
    text.replace(QChar(0x00A0), QLatin1Char(' '));
    return text;
}

QSize defaultNoteSize() {
    int baseW = 280;
    int baseH = 280;
    if (QScreen *screen = QApplication::primaryScreen()) {
        const QRect geom = utils::availableScreenGeometry(screen);
        baseW = std::clamp(geom.width() / 8, 280, 480);
        baseH = std::clamp(geom.height() / 6, 280, 480);
    }
    return QSize(static_cast<int>(baseW * 1.5), static_cast<int>(baseH * 1.5));
}

QRect circleWindowRect(const QPoint &center, const QRect &available) {
    const QSize size = circleWindowSize();
    const QRect rect(
        center.x() - size.width() / 2,
        center.y() - size.height() / 2,
        size.width(),
        size.height());
    constexpr int g = config::kShadowGutter;
    const QRect visible = utils::clampRectToAvailable(rect.adjusted(g, g, -g, -g), available);
    return QRect(visible.topLeft() - QPoint(g, g), size);
}

QRect clampCircleWindowToAvailable(const QRect &circleWindow, const QRect &available) {
    constexpr int g = config::kShadowGutter;
    const QRect visible = circleWindow.adjusted(g, g, -g, -g);
    const QRect clamped = utils::clampRectToAvailable(visible, available);
    const QPoint delta = clamped.topLeft() - visible.topLeft();
    return circleWindow.translated(delta);
}

QString chooseCollapseAnchor(
    const QRect &expanded, const QRect &available, const QString &preferredAnchor) {
    constexpr int g = config::kShadowGutter;
    constexpr int gap = config::kCollapsedCircleGapPx;
    constexpr int diameter = config::kCollapsedCircleDiameter;
    const QRect noteVis = expanded.adjusted(g, g, -g, -g);
    const auto [prefV, prefH] = splitCircleAnchor(preferredAnchor);

    const bool fitsRight = noteVis.right() + 1 + gap + diameter <= available.right() + 1;
    const bool fitsLeft = noteVis.left() - gap - diameter >= available.left();
    const bool fitsTop =
        noteVis.top() >= available.top() && noteVis.top() + diameter - 1 <= available.bottom();
    const bool fitsBottom =
        noteVis.bottom() - diameter + 1 >= available.top() &&
        noteVis.bottom() <= available.bottom();

    const bool useRight = pickAxisDirection(
        fitsRight,
        fitsLeft,
        prefH == QLatin1String("right"),
        available.right() - noteVis.right(),
        noteVis.left() - available.left());
    const bool useTop = pickAxisDirection(
        fitsTop,
        fitsBottom,
        prefV == QLatin1String("top"),
        available.bottom() - noteVis.top(),
        noteVis.bottom() - available.top());
    return QStringLiteral("%1_%2")
        .arg(useTop ? QStringLiteral("top") : QStringLiteral("bottom"),
             useRight ? QStringLiteral("right") : QStringLiteral("left"));
}

QString chooseExpandAnchor(
    const QRect &circleRect, const QSize &size, const QRect &available) {
    constexpr int g = config::kShadowGutter;
    constexpr int gap = config::kCollapsedCircleGapPx;
    const QSize clamped = clampedExpandedSize(size, available);
    const int visW = std::max(1, clamped.width() - 2 * g);
    const int height = clamped.height();
    const QRect circleVis = circleRect.adjusted(g, g, -g, -g);

    const bool fitsOpenRight = circleVis.right() + 1 + gap + visW + g <= available.right() + 1;
    const bool fitsOpenLeft = circleVis.left() - gap - visW - g >= available.left();
    const bool fitsOpenDown =
        circleVis.top() - g >= available.top() &&
        circleVis.top() - g + height - 1 <= available.bottom();
    const bool fitsOpenUp =
        circleVis.bottom() + g - height + 1 >= available.top() &&
        circleVis.bottom() + g <= available.bottom();

    const bool openRight = pickAxisDirection(
        fitsOpenRight,
        fitsOpenLeft,
        circleVis.center().x() < available.center().x(),
        available.right() - circleVis.right(),
        circleVis.left() - available.left());
    const bool openDown = pickAxisDirection(
        fitsOpenDown,
        fitsOpenUp,
        circleVis.center().y() <= available.center().y(),
        available.bottom() - circleVis.top(),
        circleVis.bottom() - available.top());
    return QStringLiteral("%1_%2")
        .arg(openDown ? QStringLiteral("top") : QStringLiteral("bottom"),
             openRight ? QStringLiteral("left") : QStringLiteral("right"));
}

QRect circleRectForExpanded(
    const QRect &expanded, const QRect &available, const QString &anchor) {
    constexpr int g = config::kShadowGutter;
    constexpr int gap = config::kCollapsedCircleGapPx;
    constexpr int diameter = config::kCollapsedCircleDiameter;
    const QSize size = circleWindowSize();
    const QString resolved = anchor.isEmpty()
                                 ? chooseCollapseAnchor(expanded, available)
                                 : normalizeCircleAnchor(anchor);
    const auto [vSide, hSide] = splitCircleAnchor(resolved);
    const QRect noteVis = expanded.adjusted(g, g, -g, -g);

    const int visX = (hSide == QLatin1String("right")) ? (noteVis.right() + 1 + gap)
                                                       : (noteVis.left() - gap - diameter);
    const int visY = (vSide == QLatin1String("top")) ? noteVis.top()
                                                     : (noteVis.bottom() - diameter + 1);
    const QRect rect(visX - g, visY - g, size.width(), size.height());
    return clampCircleWindowToAvailable(rect, available);
}

QRect expandedRectForCircle(
    const QRect &circleRect, const QSize &size, const QRect &available, const QString &anchor) {
    constexpr int g = config::kShadowGutter;
    constexpr int gap = config::kCollapsedCircleGapPx;
    const QSize clamped = clampedExpandedSize(size, available);
    const int visW = std::max(1, clamped.width() - 2 * g);
    const int visH = std::max(1, clamped.height() - 2 * g);
    const QString resolved = anchor.isEmpty()
                                 ? chooseExpandAnchor(circleRect, size, available)
                                 : normalizeCircleAnchor(anchor);
    const auto [vSide, hSide] = splitCircleAnchor(resolved);
    const QRect circleVis = circleRect.adjusted(g, g, -g, -g);

    const int noteVisX = (hSide == QLatin1String("left")) ? (circleVis.right() + 1 + gap)
                                                          : (circleVis.left() - gap - visW);
    const int noteVisY = (vSide == QLatin1String("top")) ? circleVis.top()
                                                         : (circleVis.bottom() - visH + 1);
    return utils::clampRectToAvailable(
        QRect(noteVisX - g, noteVisY - g, clamped.width(), clamped.height()), available);
}

QRect decoratorPickerRect(
    const QRect &noteVis,
    const QSize &pickerSize,
    const QRect &available,
    const QRect &circleVis,
    int gap) {
    const int pickerW = pickerSize.width();
    const int pickerH = pickerSize.height();
    const int minY = available.top() + gap;
    const int maxY = std::max(minY, available.bottom() - pickerH - gap);
    const int targetY = std::clamp(noteVis.top(), minY, maxY);

    const int rightX = noteVis.right() + 1 + gap;
    const int leftX = noteVis.left() - pickerW - gap;
    const bool hasCircle = !circleVis.isEmpty();

    const auto overlapsCircle = [&](const QRect &rect) {
        if (!hasCircle) {
            return false;
        }
        return rect.intersects(circleVis.adjusted(-4, -4, 4, 4));
    };
    const auto fits = [&](const QRect &rect) {
        return rect.left() >= available.left() && rect.right() <= available.right() &&
               rect.top() >= available.top() && rect.bottom() <= available.bottom();
    };

    QList<QRect> candidates;
    candidates.append(QRect(rightX, targetY, pickerW, pickerH));
    if (hasCircle) {
        if (circleVis.center().x() >= noteVis.center().x()) {
            candidates.append(QRect(circleVis.right() + 1 + gap, targetY, pickerW, pickerH));
        }
        candidates.append(QRect(rightX, circleVis.bottom() + 1 + gap, pickerW, pickerH));
        candidates.append(QRect(rightX, circleVis.top() - pickerH - gap, pickerW, pickerH));
    }

    candidates.append(QRect(leftX, targetY, pickerW, pickerH));
    if (hasCircle) {
        if (circleVis.center().x() < noteVis.center().x()) {
            candidates.append(QRect(circleVis.left() - pickerW - gap, targetY, pickerW, pickerH));
        }
        candidates.append(QRect(leftX, circleVis.bottom() + 1 + gap, pickerW, pickerH));
        candidates.append(QRect(leftX, circleVis.top() - pickerH - gap, pickerW, pickerH));
    }

    for (const QRect &cand : candidates) {
        if (fits(cand) && !overlapsCircle(cand)) {
            return cand;
        }
    }

    for (const QRect &cand :
         {QRect(rightX, targetY, pickerW, pickerH), QRect(leftX, targetY, pickerW, pickerH)}) {
        if (fits(cand)) {
            return cand;
        }
    }

    const int maxClampX = std::max(available.left() + gap, available.right() + 1 - pickerW - gap);
    const int clampedX = std::clamp(rightX, available.left() + gap, maxClampX);
    return QRect(clampedX, targetY, pickerW, pickerH);
}

void StickyNote::setDecoratorPickerFactory(DecoratorPickerFactory factory) {
    std::lock_guard<std::mutex> lock(g_factoryMutex);
    g_decoratorPickerFactory = std::move(factory);
}

StickyNote::StickyNote(const StickyNoteInit &init, QWidget *parent)
    : QWidget(parent, Qt::FramelessWindowHint | Qt::Window),
      m_noteId(init.noteId.isEmpty() ? newUuid() : init.noteId),
      m_isDirty(init.noteId.isEmpty()),
      m_openInDb(init.alreadyOpenInDb),
      m_initialCollapsed(init.collapsed),
      m_themeName(init.theme.isEmpty() ? QString::fromLatin1(config::kDefaultTheme) : init.theme),
      m_isPinned(init.pinned),
      m_pinnedBeforeCollapse(
          init.collapsed ? std::optional<bool>(init.pinned) : std::nullopt),
      m_hideFromDock(init.hideFromDock),
      m_keepOnDesktop(init.keepOnDesktop),
      m_autoCollapseOnBlur(
          init.autoCollapseOnBlur.has_value()
              ? *init.autoCollapseOnBlur
              : readSettingBool(
                    config::kSettingAutoCollapseOnBlur, config::kDefaultAutoCollapseOnBlur)),
      m_fontSize(config::clampNoteFontSize(
          init.noteFontSize.has_value()
              ? *init.noteFontSize
              : readSettingInt(config::kSettingNoteFontSize, config::kFontSize))),
      m_decoratorType(normalizeDecorator(init.decorated)),
      m_decoratorSize(init.decoratorSize),
      m_decoratorOpacity(init.decoratorOpacity),
      m_decoratorAnchor(
          config::validDecoratorAnchors().contains(init.decoratorAnchor)
              ? init.decoratorAnchor
              : QString::fromLatin1(config::kDefaultDecoratorAnchor)),
      m_decoratorFlipH(init.decoratorFlipH),
      m_decoratorFlipV(init.decoratorFlipV),
      m_isFocused(init.noteId.isEmpty()),
      m_activatedByClick(init.noteId.isEmpty()),
      m_expandedSize(std::max(0, init.expandedWidth), std::max(0, init.expandedHeight)),
      m_preCollapseSize(m_expandedSize),
      m_circleAnchor(QString::fromLatin1(config::kDefaultCollapsedCircleAnchor)),
      m_titleIsDefault(!init.title.has_value()),
      m_title(init.title.has_value() ? *init.title : QString::fromLatin1(config::kDefaultNoteTitle)),
      m_lastEdited(init.lastEdited.has_value() ? *init.lastEdited : nowIso()),
      m_deferredContent(init.content) {
    setAttribute(Qt::WA_TranslucentBackground);
    setWindowTitle(QStringLiteral("Sticky Note"));

    m_blurCollapseTimer = new QTimer(this);
    m_blurCollapseTimer->setSingleShot(true);
    m_blurCollapseTimer->setInterval(config::kAutoCollapseSettleMs);
    connect(m_blurCollapseTimer, &QTimer::timeout, this, &StickyNote::maybeAutoCollapseOnBlur);

    m_circleHideTimer = new QTimer(this);
    m_circleHideTimer->setSingleShot(true);
    m_circleHideTimer->setInterval(config::kAutoCollapseSettleMs);
    connect(m_circleHideTimer, &QTimer::timeout, this, &StickyNote::onCircleHideSettle);

    m_initialPlacementTimer = new QTimer(this);
    m_initialPlacementTimer->setSingleShot(true);
    m_initialPlacementTimer->setInterval(kInitialPlacementFallbackMs);
    connect(
        m_initialPlacementTimer, &QTimer::timeout, this, &StickyNote::completeInitialPlacement);

    m_systemMoveTimer = new QTimer(this);
    m_systemMoveTimer->setSingleShot(true);
    m_systemMoveTimer->setInterval(250);
    connect(m_systemMoveTimer, &QTimer::timeout, this, &StickyNote::onSystemMoveSettled);

    m_saveDebounce = new QTimer(this);
    m_saveDebounce->setSingleShot(true);
    m_saveDebounce->setInterval(config::kSaveDebounceMs);
    connect(m_saveDebounce, &QTimer::timeout, this, [this]() { save(); });

    m_relockTimer = new QTimer(this);
    m_relockTimer->setSingleShot(true);
    m_relockTimer->setInterval(config::kSizeRelockDelayMs);
    connect(m_relockTimer, &QTimer::timeout, this, &StickyNote::lockSizeSlot);

    m_dprRefreshTimer = new QTimer(this);
    m_dprRefreshTimer->setSingleShot(true);
    m_dprRefreshTimer->setInterval(kDprRefreshDebounceMs);
    connect(
        m_dprRefreshTimer, &QTimer::timeout, this, [this]() { refreshForDisplayScale(false); });

    setMinimumSize(config::kMinNoteWidth, config::kMinNoteHeight);
    setupAutosave();
    setMouseTracking(true);

    if (!init.collapsed && !init.geometryData.isEmpty()) {
        m_geometryToRestore = init.geometryData;
        m_isRestoring = true;
    }

    if (init.collapsed) {
        if (m_expandedSize.width() < config::kMinNoteWidth ||
            m_expandedSize.height() < config::kMinNoteHeight) {
            m_expandedSize = defaultNoteSize();
        }
        resize(m_expandedSize);
        m_preCollapseSize = m_expandedSize;
        lockSize();
        circle()->applyTheme(utils::getTheme(m_themeName));
        if (m_titleIsDefault) {
            m_title = utils::deriveTitleFromText(plainTextFromContent(m_deferredContent));
        }
        refreshTitleDisplay();
        restoreCollapsedCircleGeometry(init.geometryData);
    } else {
        if (!init.geometryData.isEmpty()) {
            if (utils::restoreFramelessGeometry(
                    this, init.geometryData, config::kMinNoteWidth, config::kMinNoteHeight)) {
                m_initialPosition = pos();
            } else {
                resize(defaultNoteSize());
                m_geometryToRestore.clear();
                m_isRestoring = false;
            }
        } else {
            resize(defaultNoteSize());
        }
        m_expandedSize = size();
        m_preCollapseSize = m_expandedSize;
        lockSize();
        ensureExpandedUi();
    }

    const bool hasExplicitPosition = !init.collapsed && testAttribute(Qt::WA_Moved);
    m_awaitingInitialPlacement = !init.collapsed && !hasExplicitPosition && xwm::isXcbPlatform();

    if (!init.collapsed) {
        xwm::prepareWindowForMap(
            this,
            xwm::MapPrepareOptions{
                .above = effectiveNoteAbove(),
                .skipTaskbar = m_hideFromDock,
                .markPosition = hasExplicitPosition,
            });
        m_initialMapPrepared = true;
    }

    if (init.collapsed) {
        m_isCollapsed = true;
        circle()->setCollapsed(true);
        circle()->setPinned(effectiveCircleAbove());
        auto *cw = circleWindow();
        xwm::prepareWindowForMap(
            cw,
            xwm::MapPrepareOptions{
                .above = effectiveCircleAbove(),
                .skipTaskbar = effectiveCircleSkipTaskbar(),
                .markPosition = true,
                .forgetGravity = true,
            });
        m_initialCirclePrepared = true;
        m_initialCirclePos = cw->pos();
    } else {
        if (!m_awaitingInitialPlacement && (!shouldHideCircleWhenUnfocused() || m_isFocused)) {
            syncCircleToNote(false);
            if (auto *cw = liveCircleWindow()) {
                xwm::prepareWindowForMap(
                    cw,
                    xwm::MapPrepareOptions{
                        .above = effectiveCircleAbove(),
                        .skipTaskbar = true,
                        .markPosition = true,
                        .forgetGravity = true,
                    });
                m_initialCirclePrepared = true;
                m_initialCirclePos = cw->pos();
            }
        }
        if (!m_isFocused) {
            updateCompactHeader();
            syncFormatBarVisibility();
            if (m_resizeHint) {
                m_resizeHint->setFocused(false);
            }
        }
    }
}

StickyNote::~StickyNote() {
    disconnectFocusTracking();
    clearResizeCursor();
    if (!m_circleWin.isNull()) {
        m_circleWin->clearNote();
        m_circleWin->deleteLater();
        m_circleWin.clear();
    }
}

bool StickyNote::isEmpty() const {
    const QString text =
        (m_expandedUiBuilt && m_textEdit)
            ? m_textEdit->toPlainText().trimmed()
            : plainTextFromContent(m_deferredContent).trimmed();
    return text.isEmpty() && m_titleIsDefault;
}

QWidget *StickyNote::activeWindow() {
    return m_isCollapsed ? static_cast<QWidget *>(circleWindow()) : static_cast<QWidget *>(this);
}

bool StickyNote::isNoteVisible() {
    return activeWindow()->isVisible();
}

CollapsedCircleWindow *StickyNote::liveCircleWindow() const {
    return m_circleWin.data();
}

CollapsedCircleWindow *StickyNote::circleWindow() {
    if (!m_circleWin.isNull()) {
        return m_circleWin.data();
    }
    auto *cw = new CollapsedCircleWindow(this);
    CollapsedCircle *circle = cw->circle();
    connect(circle, &CollapsedCircle::collapseRequested, this, &StickyNote::collapse);
    connect(circle, &CollapsedCircle::expandRequested, this, &StickyNote::expand);
    connect(circle, &CollapsedCircle::dragFinished, this, &StickyNote::onCircleDragFinished);
    connect(circle, &CollapsedCircle::pinToggleRequested, this, &StickyNote::onCirclePinToggle);
    connect(circle, &CollapsedCircle::closeRequested, this, &QWidget::close);
    circle->applyTheme(utils::getTheme(m_themeName));
    circle->setNoteTitle(m_title);
    circle->setCollapsed(m_isCollapsed);
    circle->setNoteFocused(m_isFocused);
    circle->setPinned(m_isCollapsed ? effectiveCircleAbove() : m_isPinned);
    m_circleWin = cw;
    m_circleWidget = circle;
    return cw;
}

CollapsedCircle *StickyNote::circle() {
    CollapsedCircleWindow *cw = circleWindow();
    return m_circleWidget ? m_circleWidget.data() : cw->circle();
}

note_widgets::FindBar *StickyNote::findBar() {
    return ensureFindBar();
}

note_widgets::OptionsPanel *StickyNote::optionsPanel() const noexcept {
    return m_optionsPanel.data();
}

void StickyNote::present(bool focus, bool expandRequested, bool raiseIfUnfocused) {
    if (m_isCollapsed) {
        if (expandRequested) {
            m_initialCirclePrepared = false;
            expand();
            if (focus) {
                setFocused(true);
            }
            return;
        }
        auto *cw = circleWindow();
        if (m_initialCirclePrepared) {
            m_initialCirclePrepared = false;
        } else {
            xwm::prepareWindowForMap(
                cw,
                xwm::MapPrepareOptions{
                    .above = effectiveCircleAbove(),
                    .skipTaskbar = effectiveCircleSkipTaskbar(),
                    .markPosition = true,
                    .forgetGravity = true,
                });
        }
        if (focus || m_isFocused) {
            cw->raise();
            cw->show();
            cw->activateWindow();
        } else {
            const bool placeBehind = !raiseIfUnfocused && !effectiveCircleAbove();
            xwm::showWithoutActivating(cw, placeBehind);
            if (raiseIfUnfocused) {
                xwm::raiseWindow(cw);
            }
        }
        return;
    }

    if (m_initialMapPrepared) {
        m_initialMapPrepared = false;
    } else {
        xwm::prepareWindowForMap(
            this,
            xwm::MapPrepareOptions{
                .above = effectiveNoteAbove(),
                .skipTaskbar = m_hideFromDock,
                .markPosition = false,
            });
    }
    if (focus) {
        setFocused(true);
    }
    const bool activate = focus || m_isFocused;
    if (activate) {
        show();
    } else {
        const bool placeBehind = !raiseIfUnfocused && !effectiveNoteAbove();
        xwm::showWithoutActivating(this, placeBehind);
    }
    syncCircleToNote(true);
    if (activate) {
        raiseExpandedPair();
        activateWindow();
    } else if (raiseIfUnfocused) {
        xwm::raiseWindow(this);
        if (auto *cw = liveCircleWindow(); cw && cw->isVisible()) {
            xwm::raiseWindow(cw);
        }
    }
}

void StickyNote::setFocused(bool focused) {
    m_activatedByClick = focused;
    setBarsFocused(focused);
}

void StickyNote::setKeepOnDesktop(bool enabled) {
    const bool changed = (enabled != m_keepOnDesktop);
    m_keepOnDesktop = enabled;
    if (enabled) {
        m_blurCollapseTimer->stop();
        if (m_isPinned) {
            m_isPinned = false;
            m_pinnedBeforeCollapse.reset();
            if (m_titleBar) {
                m_titleBar->setPinned(false);
            }
            if (auto *cw = liveCircleWindow()) {
                if (cw->circle()) {
                    cw->circle()->setPinned(false);
                }
            }
        }
    }
    syncWmAboveState();
    syncCircleVisibility(false);
    refreshPinTooltip();
    if (changed || enabled) {
        markDirty(false);
        save();
    }
}

void StickyNote::setAutoCollapseOnBlur(bool enabled) {
    m_autoCollapseOnBlur = enabled;
    refreshPinTooltip();
    if (!enabled) {
        m_blurCollapseTimer->stop();
        syncWmAboveState();
        syncCircleVisibility(false);
        return;
    }
    if (shouldAutoCollapseOnBlur()) {
        collapse();
        return;
    }
    syncWmAboveState();
    syncCircleVisibility(false);
}

void StickyNote::setHiddenFromDock(bool hidden) {
    m_hideFromDock = hidden;
    m_initialMapPrepared = false;
    m_initialCirclePrepared = false;
    if (m_isCollapsed) {
        xwm::setSkipTaskbar(circleWindow(), m_hideFromDock);
    } else {
        xwm::setSkipTaskbar(this, m_hideFromDock);
        if (auto *cw = liveCircleWindow()) {
            xwm::setSkipTaskbar(cw, true);
        }
    }
}

void StickyNote::setNoteFontSize(int pointSize) {
    const int clamped = config::clampNoteFontSize(pointSize);
    if (!m_expandedUiBuilt || !m_textEdit) {
        m_fontSize = clamped;
        return;
    }
    if (clamped == m_fontSize && m_textEdit->font().pointSize() == clamped) {
        return;
    }
    m_fontSize = clamped;
    applyNoteFont();
}

void StickyNote::reapplyInitialPosition() {
    if (!m_initialPosition.has_value()) {
        return;
    }
    move(*m_initialPosition);
    if (!m_isCollapsed) {
        syncCircleToNote(false);
    }
}

void StickyNote::toggleCollapse() {
    if (m_isResizing) {
        handleMouseRelease();
    }
    if (m_isCollapsed) {
        expand();
    } else {
        collapse();
    }
}

void StickyNote::toggleCollapseFromKeyboard() {
    focus_ring::setKeyboardNavigation(true);
    if (!m_isCollapsed) {
        circleWindow()->armKeyboardFocus();
    }
    toggleCollapse();
}

void StickyNote::collapseImmediately() {
    cancelInitialPlacementWait();
    m_circleHideTimer->stop();
    circle()->stopAnimations();
    m_isRestoring = false;
    m_geometryToRestore.clear();
    m_isTransitioning = true;
    try {
        m_preCollapseSize = m_expandedSize;
        m_preCollapseRect.reset();
        m_focusBeforeCollapse.clear();
        m_pinnedBeforeCollapse = m_isPinned;
        if (m_titleBar) {
            m_titleBar->setTitleEditable(false);
        }
        m_isCollapsed = true;
        m_lastSyncedNoteRect.reset();
        if (m_resizeHint) {
            m_resizeHint->setFocused(false);
            m_resizeHint->setHovered(false);
        }

        const QRect target = restoredCircleRect();
        m_collapseTarget = target;
        m_dockedCircleRect = target;
        showCircleWindow(target, false);
        hide();
        scheduleCollapsedSurfaceRelease();
        markDirty();
    } catch (...) {
        m_isTransitioning = false;
        throw;
    }
    m_isTransitioning = false;
}

bool StickyNote::refreshForDisplayScale(bool force) {
    m_dprRefreshTimer->stop();
    m_initialMapPrepared = false;
    m_initialCirclePrepared = false;
    if (m_isClosing || m_isBeingDeleted || m_isTransitioning || m_isResizing) {
        return false;
    }

    const double curDpr = std::round(std::max(1.0, devicePixelRatioF()) * 1000.0) / 1000.0;
    const bool dprChanged = m_hasLastDpr && std::abs(curDpr - m_lastDpr) > 0.01;
    const auto nativeSize = xwm::nativeWindowSize(this);
    const int expW = std::max(1, static_cast<int>(std::lround(width() * curDpr)));
    const int expH = std::max(1, static_cast<int>(std::lround(height() * curDpr)));
    const bool nativeMismatch =
        nativeSize.has_value() &&
        (std::abs(nativeSize->width() - expW) > 2 || std::abs(nativeSize->height() - expH) > 2);
    const bool needsNoteRefresh = force || dprChanged || nativeMismatch;
    bool noteRefreshed = false;
    bool wasActive = false;

    m_lastDpr = curDpr;
    m_hasLastDpr = true;

    if (needsNoteRefresh) {
        if (m_isCollapsed || !isVisible()) {
            if (windowHandle()) {
                destroy(true, true);
            }
            noteRefreshed = true;
        } else {
            wasActive = isActiveWindow();
            const QRect target = utils::clampRectToAvailable(
                QRect(pos(), size()), availableRectAt(geometry().center()));
            m_isTransitioning = true;
            hide();
            destroy(true, true);
            m_relockTimer->stop();
            m_sizeUnlocked = false;
            setMinimumSize(config::kMinNoteWidth, config::kMinNoteHeight);
            setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
            setGeometry(target);
            lockSize(target.width(), target.height());
            const bool noteAbove = effectiveNoteAbove();
            xwm::prepareWindowForMap(
                this,
                xwm::MapPrepareOptions{
                    .above = noteAbove,
                    .skipTaskbar = m_hideFromDock,
                    .markPosition = true,
                });
            if (wasActive) {
                show();
            } else {
                xwm::showWithoutActivating(this, !noteAbove);
            }
            update();
            m_isTransitioning = false;
            noteRefreshed = true;
        }
    }

    bool circleRefreshed = false;
    if (auto *cw = liveCircleWindow()) {
        circleRefreshed = cw->refreshForDisplayScale(noteRefreshed);
        if (!m_isCollapsed && isVisible()) {
            m_lastSyncedNoteRect.reset();
            syncCircleToNote(true);
        }
    }

    if (noteRefreshed && !m_isCollapsed && isVisible() &&
        !m_decoratorPicker.isNull() && m_decoratorPicker->isVisible()) {
        if (QWindow *pickerWin = m_decoratorPicker->windowHandle()) {
            if (QWindow *noteWin = windowHandle()) {
                pickerWin->setTransientParent(noteWin);
            }
        }
        xwm::setAlwaysOnTop(m_decoratorPicker.data(), effectiveNoteAbove());
        m_decoratorPicker->raise();
    }

    if (wasActive && !m_isCollapsed && isVisible()) {
        raise();
        activateWindow();
        raiseExpandedPair();
        m_blurCollapseTimer->stop();
    }

    return noteRefreshed || circleRefreshed;
}

void StickyNote::notifyOpened() {
    if (!m_openInDb) {
        storage::getDb()->setNoteOpenStatus(m_noteId, true);
        m_openInDb = true;
    }
    emit noteOpened(m_noteId);
}

void StickyNote::onCircleDeactivated() {
    auto *cw = liveCircleWindow();
    if (m_isCollapsed || m_isBeingDeleted || m_isClosing || m_isTransitioning ||
        !shouldHideCircleWhenUnfocused() || !cw || !cw->isVisible()) {
        return;
    }
    if (!m_isFocused && !isCircleInteractionActive()) {
        m_circleHideTimer->start();
    }
}

bool StickyNote::effectiveCircleAbove() const {
    if (m_isCollapsed) {
        return m_pinnedBeforeCollapse.has_value() ? true : m_isPinned;
    }
    return effectiveNoteAbove();
}

bool StickyNote::effectiveCircleSkipTaskbar() const {
    return m_isCollapsed ? m_hideFromDock : true;
}

bool StickyNote::effectiveNoteAbove() const {
    return m_isPinned || willAutoCollapseOnBlur();
}

void StickyNote::save(bool force, std::optional<bool> isOpenOverride) {
    if (m_isBeingDeleted) {
        return;
    }
    if (!m_isDirty && !force) {
        return;
    }
    bool isOpen = true;
    if (isOpenOverride.has_value()) {
        isOpen = *isOpenOverride;
    } else {
        const bool isQuitting = qApp && qApp->property("is_quitting").toBool();
        if (isQuitting) {
            isOpen = true;
        } else {
            isOpen = !m_isClosing && isNoteVisible();
        }
    }

    const QByteArray geoBlob = m_isCollapsed ? circleWindow()->saveGeometry() : saveGeometry();
    const QString content =
        (m_expandedUiBuilt && m_textEdit) ? m_textEdit->toHtml() : m_deferredContent;
    const QSize savedSize = savedExpandedSize();

    storage::NoteRecord rec;
    rec.id = m_noteId;
    rec.content = content;
    rec.geometry = geoBlob;
    rec.theme = m_themeName;
    rec.collapsed = m_isCollapsed;
    rec.title = m_title;
    rec.lastEdited = m_lastEdited;
    rec.pinned = m_isPinned;
    rec.decorated = m_decoratorType;
    rec.decoratorSize = m_decoratorSize;
    rec.decoratorOpacity = m_decoratorOpacity;
    rec.decoratorAnchor = m_decoratorAnchor;
    rec.decoratorFlipH = m_decoratorFlipH;
    rec.decoratorFlipV = m_decoratorFlipV;
    rec.expandedWidth = savedSize.width();
    rec.expandedHeight = savedSize.height();
    rec.isOpen = isOpen;
    rec.keepOnDesktop = m_keepOnDesktop;

    storage::getDb()->saveNote(rec, isOpen);
    m_saveDebounce->stop();
    m_autosaveTimer->stop();
    m_isDirty = false;
    emit noteSaved(m_noteId);
}

void StickyNote::discardAndClose() {
    closeOptionsPanel();
    closeDecoratorPicker();
    m_isBeingDeleted = true;
    close();
    deleteLater();
}

void StickyNote::markOpenInDb(bool open) {
    m_openInDb = open;
}

void StickyNote::attachDecoratorPicker(QWidget *picker) {
    if (!picker) {
        return;
    }
    if (m_decoratorPicker.data() == picker) {
        return;
    }
    if (!m_decoratorPicker.isNull()) {
        closeDecoratorPicker();
    }
    picker->adjustSize();
    const QPoint bgPos = m_bgWidget ? m_bgWidget->mapToGlobal(QPoint(0, 0)) : mapToGlobal(QPoint(0, 0));
    const QSize bgSize = m_bgWidget ? m_bgWidget->size() : size();
    const QRect noteVis(bgPos, bgSize);
    QScreen *scr = screen() ? screen() : QApplication::primaryScreen();
    const QRect screenGeo =
        scr ? utils::availableScreenGeometry(scr) : QRect(0, 0, 1920, 1080);

    constexpr int g = config::kShadowGutter;
    QRect circleVis;
    if (auto *cw = liveCircleWindow(); cw && cw->isVisible()) {
        const QRect cg = cw->geometry();
        if (cg.isValid() && !cg.isEmpty()) {
            circleVis = cg.adjusted(g, g, -g, -g);
        }
    }

    const QRect pickerRect = decoratorPickerRect(noteVis, picker->size(), screenGeo, circleVis);
    m_decoratorPicker = picker;
    m_decoratorPickerActive = true;
    if (picker->metaObject()->indexOfSlot("setOwnerNote(washi::StickyNote*)") >= 0) {
        QMetaObject::invokeMethod(
            picker,
            "setOwnerNote",
            Qt::DirectConnection,
            Q_ARG(washi::StickyNote *, this));
    }
    picker->move(pickerRect.topLeft());
    xwm::prepareWindowForMap(
        picker,
        xwm::MapPrepareOptions{
            .above = effectiveNoteAbove(),
            .skipTaskbar = true,
            .markPosition = true,
        });
    if (QWindow *pickerWin = picker->windowHandle()) {
        if (QWindow *noteWin = windowHandle()) {
            pickerWin->setTransientParent(noteWin);
        }
    }
    connect(picker, &QObject::destroyed, this, &StickyNote::onDecoratorPickerDismissed, Qt::UniqueConnection);
    if (!m_isFocused && !m_isCollapsed) {
        setBarsFocused(true);
    }
    picker->show();
    picker->raise();
    picker->activateWindow();
}

void StickyNote::openFindBar() {
    if (m_isCollapsed) {
        return;
    }
    ensureExpandedUi();
    if (!m_isFocused) {
        setBarsFocused(true);
    }
    auto *bar = ensureFindBar();
    if (!bar->isVisible()) {
        m_findAnchorPos = m_textEdit->textCursor().selectionStart();
    }

    const QTextCursor cursor = m_textEdit->textCursor();
    if (cursor.hasSelection()) {
        const QString selected = cursor.selectedText();
        if (!selected.isEmpty() && !selected.contains(QChar(0x2029)) &&
            !selected.contains(QLatin1Char('\n'))) {
            m_findAnchorPos = cursor.selectionStart();
            const QSignalBlocker blocker(bar->input());
            bar->setQuery(selected);
        }
    }

    bar->show();
    bar->raise();
    if (m_resizeHint && m_resizeHint->isVisible()) {
        m_resizeHint->raise();
    }
    bar->focusInput(true);
    refreshFindMatches(true);
}

void StickyNote::closeFindBar(bool restoreFocus) {
    if (!m_findBar) {
        return;
    }
    std::optional<QPair<int, int>> activeSpan;
    if (m_findCurrentIndex >= 0 && m_findCurrentIndex < m_findMatches.size()) {
        activeSpan = m_findMatches.at(m_findCurrentIndex);
    }

    m_findMatches.clear();
    m_findCurrentIndex = -1;
    if (m_textEdit) {
        m_textEdit->setExtraSelections({});
    }

    if (m_findBar->isVisible()) {
        m_findBar->hide();
    }

    if (restoreFocus && !m_isCollapsed && m_textEdit && m_textEdit->isVisible()) {
        if (activeSpan.has_value()) {
            const int docLen = m_textEdit->document()->characterCount();
            const int start = activeSpan->first;
            const int end = activeSpan->second;
            if (start >= 0 && start < end && end < docLen) {
                QTextCursor cur = m_textEdit->textCursor();
                cur.setPosition(start);
                cur.setPosition(end, QTextCursor::KeepAnchor);
                m_textEdit->setTextCursor(cur);
                m_textEdit->ensureCursorVisible();
            }
        }
        m_textEdit->setFocus(Qt::OtherFocusReason);
    }
}

void StickyNote::findNext() {
    if (!m_findBar) {
        return;
    }
    if (m_findMatches.isEmpty()) {
        if (!m_findBar->query().isEmpty()) {
            refreshFindMatches(true);
        }
        return;
    }
    m_findCurrentIndex = (m_findCurrentIndex + 1) % m_findMatches.size();
    m_findAnchorPos = m_findMatches.at(m_findCurrentIndex).first;
    applyFindHighlights(true);
}

void StickyNote::findPrevious() {
    if (!m_findBar) {
        return;
    }
    if (m_findMatches.isEmpty()) {
        if (!m_findBar->query().isEmpty()) {
            refreshFindMatches(true);
        }
        return;
    }
    const qsizetype n = m_findMatches.size();
    m_findCurrentIndex = static_cast<int>((m_findCurrentIndex - 1 + n) % n);
    m_findAnchorPos = m_findMatches.at(m_findCurrentIndex).first;
    applyFindHighlights(true);
}

void StickyNote::onDecoratorConfigChanged(
    const QString &decType,
    double size,
    double opacity,
    const QString &anchor,
    bool flipH,
    bool flipV) {
    m_decoratorType = normalizeDecorator(decType);
    m_decoratorSize = size;
    m_decoratorOpacity = opacity;
    m_decoratorAnchor = config::validDecoratorAnchors().contains(anchor)
                            ? anchor
                            : QString::fromLatin1(config::kDefaultDecoratorAnchor);
    m_decoratorFlipH = flipH;
    m_decoratorFlipV = flipV;

    if (m_decorator) {
        if (isDecorated()) {
            m_decorator->setDecorator(m_decoratorType);
            m_decorator->setOpacity(m_decoratorOpacity);
            m_decorator->setFlip(m_decoratorFlipH, m_decoratorFlipV);
            if (!m_isCollapsed) {
                m_decorator->show();
                updateDecoratorGeometry();
            } else {
                m_decorator->hide();
            }
        } else {
            m_decorator->setDecorator(QStringLiteral("none"));
            m_decorator->hide();
        }
    }
    if (!m_optionsPanel.isNull()) {
        m_optionsPanel->setDecoratorType(m_decoratorType);
    }
    markDirty(false);
    save();
}

void StickyNote::onDecoratorChanged(const QString &decType) {
    m_decoratorType = normalizeDecorator(decType);
    m_decoratorFlipH = false;
    m_decoratorFlipV = false;
    if (m_decorator) {
        if (isDecorated()) {
            m_decorator->setDecorator(m_decoratorType);
            m_decorator->setFlip(false, false);
            m_decorator->setOpacity(m_decoratorOpacity);
            if (!m_isCollapsed) {
                m_decorator->show();
                updateDecoratorGeometry();
            } else {
                m_decorator->hide();
            }
        } else {
            m_decorator->setDecorator(QStringLiteral("none"));
            m_decorator->hide();
        }
    }
    if (!m_optionsPanel.isNull()) {
        m_optionsPanel->setDecoratorType(m_decoratorType);
    }
    markDirty(false);
    save();
}

void StickyNote::toggleDecorator(bool enabled) {
    if (enabled) {
        if (!isDecorated()) {
            m_decoratorType = QString::fromLatin1(decorators::kDefaultDecoratorId);
            m_decoratorFlipH = false;
            m_decoratorFlipV = false;
        }
    } else {
        m_decoratorType = QStringLiteral("none");
        m_decoratorFlipH = false;
        m_decoratorFlipV = false;
    }

    if (m_decorator) {
        if (isDecorated()) {
            m_decorator->setDecorator(m_decoratorType);
            m_decorator->setFlip(m_decoratorFlipH, m_decoratorFlipV);
            m_decorator->setOpacity(m_decoratorOpacity);
            if (!m_isCollapsed) {
                m_decorator->show();
                updateDecoratorGeometry();
            } else {
                m_decorator->hide();
            }
        } else {
            m_decorator->setDecorator(QStringLiteral("none"));
            m_decorator->hide();
        }
    }
    if (!m_optionsPanel.isNull()) {
        m_optionsPanel->setDecoratorType(m_decoratorType);
    }
    markDirty(false);
    save();
}

bool StickyNote::event(QEvent *event) {
    if (compat::isDevicePixelRatioChangeEvent(event)) {
        m_dprRefreshTimer->start();
    }
    return QWidget::event(event);
}

void StickyNote::showEvent(QShowEvent *event) {
    QWidget::showEvent(event);
    ensureExpandedUi();
    if (m_borderOverlay) {
        m_borderOverlay->syncToTarget();
    }
    m_lastDpr = std::round(std::max(1.0, devicePixelRatioF()) * 1000.0) / 1000.0;
    m_hasLastDpr = true;
    connectFocusTracking();

    const qulonglong wid = static_cast<qulonglong>(winId());
    if (!(property("_washi_prepared_win_id").toULongLong() == wid &&
          property("_washi_prepared_resize_gravity").toBool())) {
        xwm::setResizeGravity(this);
        xwm::setTransparentBackground(this);
    }
    applyExpandedShadow();
    notifyOpened();

    if (!m_isCollapsed && !m_isClosing && !m_isTransitioning) {
        if (m_awaitingInitialPlacement) {
            if (testAttribute(Qt::WA_Moved)) {
                cancelInitialPlacementWait();
                syncCircleToNote(true);
            } else {
                m_initialPlacementMoved = false;
                m_initialPlacementPainted = false;
                m_initialPlacementTimer->start(kInitialPlacementFallbackMs);
            }
        } else {
            syncCircleToNote(true);
        }
    }

    if (!m_geometryToRestore.isEmpty()) {
        const QByteArray geo = std::move(m_geometryToRestore);
        m_geometryToRestore.clear();
        QTimer::singleShot(50, this, [self = QPointer<StickyNote>(this), geo]() {
            if (self) {
                self->applyRestoredGeometry(geo);
            }
        });
    }

    const bool effectiveAbove = effectiveNoteAbove();
    const bool reassertPin = effectiveAbove || m_hasBeenShown;
    m_hasBeenShown = true;
    if (reassertPin || m_hideFromDock) {
        QTimer::singleShot(0, this, [self = QPointer<StickyNote>(this), reassertPin]() {
            if (!self || !self->isVisible() || self->m_isCollapsed) {
                return;
            }
            if (reassertPin && !xwm::hasPendingQuietMap(self.data())) {
                xwm::setAlwaysOnTop(self.data(), self->effectiveNoteAbove());
            }
            if (self->m_hideFromDock) {
                xwm::setSkipTaskbar(self.data(), true);
            }
        });
    }
}

void StickyNote::changeEvent(QEvent *event) {
    QWidget::changeEvent(event);
    if (event->type() == QEvent::WindowStateChange) {
        const Qt::WindowStates bad = Qt::WindowMaximized | Qt::WindowFullScreen;
        if (windowState() & bad) {
            QTimer::singleShot(0, this, [this, bad]() {
                setWindowState(windowState() & ~bad);
            });
        }
        if (!m_isCollapsed && !m_isTransitioning) {
            if (isMinimized()) {
                m_blurCollapseTimer->stop();
                closeDecoratorPicker();
                if (auto *cw = liveCircleWindow()) {
                    cw->hideFromNote();
                }
            } else if (isVisible()) {
                syncCircleToNote(true);
            }
        }
    } else if (event->type() == QEvent::ActivationChange) {
        if (m_isBeingDeleted) {
            return;
        }
        if (isActiveWindow()) {
            m_blurCollapseTimer->stop();
            m_circleHideTimer->stop();
            if (!m_isCollapsed) {
                raiseExpandedPair();
            }
            if (m_activatedByClick && !m_isResizing) {
                setBarsFocused(true);
            }
        } else {
            clearResizeCursor();
            if (m_resizeHint) {
                m_resizeHint->setHovered(false);
            }
            if (m_isResizing) {
                handleMouseRelease();
            }
            m_activatedByClick = false;
            if (willAutoCollapseOnBlur()) {
                scheduleBlurCollapse();
            } else if (!hasVisibleInspectorOrMenu()) {
                setBarsFocused(false);
            }
        }
    }
}

void StickyNote::leaveEvent(QEvent *event) {
    clearResizeCursor();
    if (m_resizeHint && !m_isResizing) {
        m_resizeHint->setHovered(false);
    }
    QWidget::leaveEvent(event);
}

void StickyNote::hideEvent(QHideEvent *event) {
    m_initialMapPrepared = false;
    m_blurCollapseTimer->stop();
    m_circleHideTimer->stop();
    m_initialPlacementTimer->stop();
    if (m_isResizing) {
        handleMouseRelease();
    }
    clearResizeCursor();
    if (m_resizeHint) {
        m_resizeHint->setHovered(false);
    }
    if (!m_isCollapsed && !m_isTransitioning) {
        closeDecoratorPicker();
        if (auto *cw = liveCircleWindow()) {
            m_initialCirclePrepared = false;
            cw->hideFromNote();
        }
    }
    QWidget::hideEvent(event);
}

void StickyNote::paintEvent(QPaintEvent *event) {
    Q_UNUSED(event);
    if (m_isCollapsed || !m_bgWidget || !m_bgWidget->isVisible()) {
        return;
    }
    QPainter p(this);
    const auto &prof = config::kShadowBodyExpanded;
    shadow::paintRoundedShadow(
        p,
        m_bgWidget->geometry(),
        devicePixelRatioF(),
        prof.blur,
        prof.offsetY,
        prof.alpha,
        config::kShadowGutter,
        config::kCornerRadiusPx);
    p.end();
    if (m_awaitingInitialPlacement) {
        m_initialPlacementPainted = true;
        maybeFinishInitialPlacement();
    }
}

bool StickyNote::eventFilter(QObject *obj, QEvent *event) {
    const QEvent::Type t = event->type();
    switch (t) {
    case QEvent::MouseButtonPress: {
        const auto *me = static_cast<const QMouseEvent *>(event);
        if (me->button() == Qt::LeftButton) {
            const QPoint gpos = me->globalPosition().toPoint();
            if (tryStartResize(gpos)) {
                return true;
            }
            if (isTitleDragTarget(obj)) {
                auto *titleWidget = m_titleBar->dragHandle()->titleWidget();
                if (titleWidget->isEditing()) {
                    titleWidget->commitEdit();
                }
                m_dragPending = true;
                m_dragPendingObj = obj;
                m_dragStartGlobal = gpos;
                m_dragStartWindowPos = pos();
                m_activatedByClick = true;
                if (!m_isFocused && !m_isCollapsed) {
                    setBarsFocused(true);
                }
                return true;
            }
        }
        m_activatedByClick = true;
        if (!m_isFocused) {
            setBarsFocused(true);
            if (m_textEdit &&
                (obj == m_textEdit || obj == m_textEdit->viewport())) {
                const QPoint gpos = me->globalPosition().toPoint();
                const QPoint vpos = m_textEdit->viewport()->mapFromGlobal(gpos);
                m_textEdit->setTextCursor(m_textEdit->cursorForPosition(vpos));
                m_textEdit->setFocus();
            }
        }
        break;
    }
    case QEvent::MouseButtonDblClick: {
        const auto *me = static_cast<const QMouseEvent *>(event);
        if (me->button() == Qt::LeftButton) {
            clearPendingDrag();
            m_isDragging = false;
            if (isTitleDragTarget(obj)) {
                m_activatedByClick = true;
                if (!m_isFocused && !m_isCollapsed) {
                    setBarsFocused(true);
                }
            }
        }
        return false;
    }
    case QEvent::KeyPress: {
        if (m_textEdit && obj == m_textEdit && m_findBar && m_findBar->isVisible()) {
            const auto *ke = static_cast<const QKeyEvent *>(event);
            const auto mods = ke->modifiers() & ~Qt::KeypadModifier;
            if (ke->key() == Qt::Key_Escape && mods == Qt::NoModifier) {
                closeFindBar();
                return true;
            }
            if (ke->key() == Qt::Key_F3) {
                if (mods == Qt::ShiftModifier) {
                    findPrevious();
                    return true;
                }
                if (mods == Qt::NoModifier) {
                    findNext();
                    return true;
                }
            }
        }
        break;
    }
    case QEvent::MouseMove: {
        const auto *me = static_cast<const QMouseEvent *>(event);
        if (handleMouseMove(me->globalPosition().toPoint(), me->buttons())) {
            return true;
        }
        break;
    }
    case QEvent::MouseButtonRelease: {
        if (handleMouseRelease()) {
            return true;
        }
        break;
    }
    default:
        break;
    }
    return QWidget::eventFilter(obj, event);
}

void StickyNote::mousePressEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton) {
        if (tryStartResize(event->globalPosition().toPoint())) {
            event->accept();
            return;
        }
    }
    QWidget::mousePressEvent(event);
}

void StickyNote::mouseMoveEvent(QMouseEvent *event) {
    if (handleMouseMove(event->globalPosition().toPoint(), event->buttons())) {
        event->accept();
        return;
    }
    QWidget::mouseMoveEvent(event);
}

void StickyNote::mouseReleaseEvent(QMouseEvent *event) {
    if (handleMouseRelease()) {
        event->accept();
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

void StickyNote::moveEvent(QMoveEvent *event) {
    QWidget::moveEvent(event);
    if (m_systemMoveActive) {
        m_systemMoveTimer->start();
    }
    if (!m_isTransitioning && !m_isCollapsed) {
        if (m_awaitingInitialPlacement) {
            if (isVisible() && (event->spontaneous() || testAttribute(Qt::WA_Moved))) {
                m_initialPlacementMoved = true;
                maybeFinishInitialPlacement();
            }
        } else {
            syncCircleToNote(false);
        }
    }
    if (m_isRestoring && !m_applyingRestoredGeometry && isVisible() &&
        !event->spontaneous() && m_initialPosition.has_value() &&
        event->pos() != *m_initialPosition) {
        m_isRestoring = false;
        m_geometryToRestore.clear();
    }
    if (m_isRestoring) {
        return;
    }
    if (!m_isTransitioning && !m_isCollapsed && !m_sizeUnlocked && !m_isResizing &&
        (!m_lastExpandedPos.has_value() || event->pos() != *m_lastExpandedPos)) {
        m_dockedCircleRect.reset();
        m_lastExpandedPos.reset();
    }
    markDirty();
    if (!m_decoratorPicker.isNull() && m_decoratorPicker->isVisible() && !event->oldPos().isNull()) {
        const QPoint delta = event->pos() - event->oldPos();
        const QRect target(m_decoratorPicker->pos() + delta, m_decoratorPicker->size());
        QScreen *scr = utils::screenForRect(target, screen());
        const QRect avail =
            scr ? utils::availableScreenGeometry(scr) : availableRectAt(target.center());
        const QRect clamped =
            (avail.isValid() && !avail.isEmpty()) ? utils::clampRectToAvailable(target, avail) : target;
        m_decoratorPicker->move(clamped.topLeft());
    }
}

void StickyNote::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    m_lastResizeEventTs = std::chrono::steady_clock::now();
    if (!m_isTransitioning && !m_isCollapsed) {
        if (!m_isRestoring) {
            m_dockedCircleRect.reset();
            m_lastExpandedPos.reset();
        }
        syncCircleToNote(false);
    }
    if (!m_isCollapsed) {
        updateCompactHeader();
    }
    syncFormatBarVisibility();
    updateDecoratorGeometry();
    updateResizeHintGeometry();
    if (m_borderOverlay) {
        m_borderOverlay->syncToTarget();
    }
    if (m_sizeUnlocked) {
        m_relockTimer->start();
    }
    if (!m_isRestoring) {
        markDirty();
    }
}

void StickyNote::closeEvent(QCloseEvent *event) {
    const bool isQuitting = qApp && qApp->property("is_quitting").toBool();
    m_isClosing = true;
    cancelInitialPlacementWait();
    disconnectFocusTracking();
    m_blurCollapseTimer->stop();
    m_circleHideTimer->stop();
    m_systemMoveTimer->stop();
    m_systemMoveActive = false;
    clearPendingDrag();
    if (m_isResizing) {
        handleMouseRelease();
    }
    clearResizeCursor();
    closeDecoratorPicker();
    closeOptionsPanel();
    if (auto *cw = liveCircleWindow()) {
        cw->hideFromNote();
    }
    hide();

    if (!m_isBeingDeleted) {
        const bool autoDelete = readSettingBool(
            config::kSettingAutoDeleteEmpty, config::kDefaultAutoDeleteEmpty);
        if (autoDelete && isEmpty()) {
            m_isBeingDeleted = true;
            emit noteDeleted(m_noteId);
            if (auto *cw = liveCircleWindow()) {
                cw->clearNote();
                cw->deleteLater();
            }
            deleteLater();
        } else {
            save(true);
            if (isQuitting) {
                storage::getDb()->setNoteOpenStatus(m_noteId, true);
            } else {
                m_openInDb = false;
                storage::getDb()->setNoteOpenStatus(m_noteId, false);
                emit noteClosed(m_noteId);
            }
        }
    } else if (auto *cw = liveCircleWindow()) {
        cw->clearNote();
        cw->deleteLater();
    }

    QWidget::closeEvent(event);
    m_isClosing = false;
}

void StickyNote::autosaveTick() {
    if (m_isDirty) {
        save();
    }
}

void StickyNote::maybeAutoCollapseOnBlur() {
    if (!shouldAutoCollapseOnBlur()) {
        if (!m_isCollapsed && isVisible() && !isActiveWindow() && !hasVisibleInspectorOrMenu()) {
            setBarsFocused(false);
        }
        return;
    }
    collapse();
}

void StickyNote::onCircleHideSettle() {
    syncCircleVisibility(false);
}

void StickyNote::completeInitialPlacement() {
    if (!m_awaitingInitialPlacement) {
        return;
    }
    cancelInitialPlacementWait();
    m_lastSyncedNoteRect.reset();
    if (!m_isCollapsed && !m_isBeingDeleted && !m_isClosing && !m_isTransitioning &&
        isVisible() && !isMinimized()) {
        syncCircleToNote(true);
    }
}

void StickyNote::onSystemMoveSettled() {
    m_systemMoveActive = false;
    if (!isActiveWindow()) {
        scheduleBlurCollapse();
    }
}

void StickyNote::onAppFocusWindowChanged(QWindow *window) {
    if (m_isBeingDeleted || m_isClosing || m_isCollapsed || !isVisible()) {
        return;
    }
    if (window && windowBelongsToNote(window)) {
        m_blurCollapseTimer->stop();
        return;
    }
    scheduleBlurCollapse();
    if (shouldHideCircleWhenUnfocused() && !m_isFocused) {
        if (auto *cw = liveCircleWindow(); cw && cw->isVisible()) {
            m_circleHideTimer->start();
        }
    }
}

void StickyNote::onPinToggled(bool pinned) {
    m_isPinned = pinned;
    m_pinnedBeforeCollapse.reset();
    if (pinned) {
        m_blurCollapseTimer->stop();
    }
    if (auto *cw = liveCircleWindow()) {
        if (cw->circle()) {
            cw->circle()->setPinned(pinned);
        }
        xwm::setAlwaysOnTop(cw, effectiveCircleAbove());
    }
    xwm::setAlwaysOnTop(this, effectiveNoteAbove());
    if (!m_decoratorPicker.isNull() && m_decoratorPicker->isVisible()) {
        xwm::setAlwaysOnTop(m_decoratorPicker.data(), effectiveNoteAbove());
    }
    syncCircleVisibility(false);
    refreshPinTooltip();
    markDirty(false);
    save();
}

void StickyNote::onKeepOnDesktopToggled(bool enabled) {
    setKeepOnDesktop(enabled);
    closeOptionsPanel();
}

void StickyNote::handleDelete() {
    closeOptionsPanel();
    m_isBeingDeleted = true;
    emit noteDeleted(m_noteId);
    close();
    deleteLater();
}

void StickyNote::showOptionsPanel() {
    if (!m_optionsPanel.isNull()) {
        closeOptionsPanel();
        return;
    }
    ensureExpandedUi();
    auto *panel = new note_widgets::OptionsPanel(
        m_themeName, m_decoratorType, this, m_keepOnDesktop, m_autoCollapseOnBlur);
    connect(panel, &note_widgets::OptionsPanel::themeSelected, this, &StickyNote::changeTheme);
    connect(panel, &note_widgets::OptionsPanel::deleteRequested, this, &StickyNote::handleDelete);
    connect(panel, &note_widgets::OptionsPanel::notesListRequested, this, &StickyNote::notesListRequested);
    connect(
        panel,
        &note_widgets::OptionsPanel::keepOnDesktopToggled,
        this,
        &StickyNote::onKeepOnDesktopToggled);
    connect(
        panel,
        &note_widgets::OptionsPanel::decoratorPickerRequested,
        this,
        &StickyNote::showDecoratorPicker);
    connect(
        panel,
        &note_widgets::OptionsPanel::decoratorChanged,
        this,
        &StickyNote::onDecoratorChanged);
    connect(
        panel,
        &note_widgets::OptionsPanel::decoratorToggled,
        this,
        &StickyNote::toggleDecorator);
    connect(panel, &note_widgets::OptionsPanel::dismissed, this, &StickyNote::onPanelDismissed);

    auto *btn = m_titleBar->optsBtn();
    const QPoint btnBottomLeft = btn->mapToGlobal(QPoint(0, btn->height()));
    panel->adjustSize();
    const int x = btnBottomLeft.x() + btn->width() - panel->width();
    panel->move(QPoint(x, btnBottomLeft.y()));
    m_optionsPanel = panel;
    panel->show();
}

void StickyNote::showDecoratorPicker() {
    closeOptionsPanel();
    if (!m_decoratorPicker.isNull()) {
        closeDecoratorPicker();
        return;
    }

    DecoratorPickerFactory factory;
    {
        std::lock_guard<std::mutex> lock(g_factoryMutex);
        factory = g_decoratorPickerFactory;
    }
    if (factory) {
        if (QWidget *picker = factory(this)) {
            attachDecoratorPicker(picker);
        }
        return;
    }
    emit decoratorPickerRequested();
}

void StickyNote::closeOptionsPanel() {
    if (!m_optionsPanel.isNull()) {
        auto *old = m_optionsPanel.data();
        m_optionsPanel.clear();
        old->close();
    }
    if (m_titleBar && m_titleBar->controlsBuilt() && m_titleBar->optsBtn()) {
        m_titleBar->optsBtn()->clearHover();
    }
}

void StickyNote::onPanelDismissed(note_widgets::OptionsPanel *panel) {
    if (m_optionsPanel.data() == panel) {
        m_optionsPanel.clear();
    }
    if (!isActiveWindow()) {
        if (willAutoCollapseOnBlur()) {
            scheduleBlurCollapse();
        } else {
            setBarsFocused(false);
        }
    }
    if (m_titleBar && m_titleBar->controlsBuilt() && m_titleBar->optsBtn()) {
        m_titleBar->optsBtn()->clearHover();
    }
}

void StickyNote::onDecoratorPickerDismissed() {
    if (!m_decoratorPickerActive) {
        return;
    }
    m_decoratorPickerActive = false;
    m_decoratorPicker.clear();
    if (m_isBeingDeleted || m_isClosing || m_isCollapsed || !isVisible() || isMinimized()) {
        return;
    }
    if (!isActiveWindow()) {
        if (willAutoCollapseOnBlur()) {
            scheduleBlurCollapse();
        } else {
            setBarsFocused(false);
        }
    }
}

void StickyNote::onDecoratorPickerClosed(QWidget *picker, bool restoreFocus) {
    if (!m_decoratorPickerActive || !picker ||
        (!m_decoratorPicker.isNull() && m_decoratorPicker.data() != picker)) {
        return;
    }
    m_decoratorPickerActive = false;
    m_decoratorPicker.clear();
    if (m_isBeingDeleted || m_isClosing || m_isCollapsed || !isVisible() || isMinimized()) {
        return;
    }
    if (restoreFocus) {
        m_blurCollapseTimer->stop();
        m_circleHideTimer->stop();
        m_activatedByClick = true;
        setBarsFocused(true);
        raiseExpandedPair();
        activateWindow();
        return;
    }
    if (!isActiveWindow()) {
        if (willAutoCollapseOnBlur()) {
            scheduleBlurCollapse();
        } else {
            setBarsFocused(false);
        }
    }
}

void StickyNote::changeTheme(const QString &themeName) {
    m_themeName = themeName;
    applyTheme(utils::getTheme(themeName));
    emit themeChanged(m_themeName);
    closeOptionsPanel();
    markDirty(false);
    save();
}

void StickyNote::onTitleCommitted(const QString &rawText) {
    const QString cleaned = rawText.trimmed().left(config::kMaxTitleLength);
    if (cleaned.isEmpty()) {
        refreshTitleDisplay();
        return;
    }
    if (cleaned == m_title && !m_titleIsDefault) {
        return;
    }
    m_title = cleaned;
    m_titleIsDefault = false;
    m_lastEdited = nowIso();
    refreshTitleDisplay();
    emit titleChanged(m_noteId, m_title);
    markDirty();
}

void StickyNote::focusBodyAfterTitleEdit() {
    if (!m_isCollapsed && m_textEdit && m_textEdit->isVisible()) {
        m_textEdit->setFocus(Qt::OtherFocusReason);
    }
}

void StickyNote::onBodyChanged() {
    m_lastEdited = nowIso();
    if (m_titleIsDefault && m_textEdit) {
        const QTextBlock firstBlock = m_textEdit->document()->begin();
        const QString newTitle =
            utils::deriveTitleFromText(firstBlock.isValid() ? firstBlock.text() : QString());
        if (newTitle != m_title) {
            m_title = newTitle;
            refreshTitleDisplay();
            emit titleChanged(m_noteId, m_title);
        }
    }
    markDirty();
    if (m_findBar && m_findBar->isVisible()) {
        refreshFindMatches(false);
    }
}

void StickyNote::refreshFormatBar() {
    if (!m_formatBar || !m_formatBar->buttonsBuilt() || !m_textEdit) {
        return;
    }
    const QTextCharFormat fmt = m_textEdit->currentCharFormat();
    const QTextCursor cursor = m_textEdit->textCursor();
    m_formatBar->boldBtn()->setChecked(fmt.fontWeight() >= QFont::Bold);
    m_formatBar->italicBtn()->setChecked(fmt.fontItalic());
    m_formatBar->underlineBtn()->setChecked(fmt.fontUnderline());

    const bool inChecklist = cursorInChecklist(cursor);
    if (inChecklist) {
        m_formatBar->strikeBtn()->setEnabled(false);
        m_formatBar->strikeBtn()->setChecked(false);
    } else {
        m_formatBar->strikeBtn()->setEnabled(true);
        m_formatBar->strikeBtn()->setChecked(m_textEdit->isStrikethrough(cursor));
    }

    const QTextList *curList = cursor.currentList();
    const bool isOrdered =
        curList != nullptr && !inChecklist && richtext::isOrderedListFormat(curList->format());
    const bool isBullet = curList != nullptr && !inChecklist && !isOrdered;
    m_formatBar->bulletBtn()->setChecked(isBullet);
    m_formatBar->numberedBtn()->setChecked(isOrdered);
    m_formatBar->checklistBtn()->setChecked(inChecklist);
}

void StickyNote::toggleBold() {
    if (!m_textEdit) {
        return;
    }
    const bool isBold = m_textEdit->currentCharFormat().fontWeight() >= QFont::Bold;
    QTextCharFormat fmt;
    fmt.setFontWeight(isBold ? QFont::Normal : QFont::Bold);
    m_textEdit->mergeCurrentCharFormat(fmt);
}

void StickyNote::toggleItalic() {
    if (!m_textEdit) {
        return;
    }
    const bool isItalic = m_textEdit->currentCharFormat().fontItalic();
    QTextCharFormat fmt;
    fmt.setFontItalic(!isItalic);
    m_textEdit->mergeCurrentCharFormat(fmt);
}

void StickyNote::toggleUnderline() {
    if (!m_textEdit) {
        return;
    }
    const bool isUnderline = m_textEdit->currentCharFormat().fontUnderline();
    QTextCharFormat fmt;
    fmt.setFontUnderline(!isUnderline);
    m_textEdit->mergeCurrentCharFormat(fmt);
}

void StickyNote::toggleStrike() {
    if (!m_textEdit) {
        return;
    }
    const QTextCursor cursor = m_textEdit->textCursor();
    if (cursorInChecklist(cursor)) {
        return;
    }
    if (cursor.hasSelection()) {
        const QTextDocument *doc = m_textEdit->document();
        const QTextBlock startBlock = doc->findBlock(cursor.selectionStart());
        const QTextBlock endBlock = doc->findBlock(cursor.selectionEnd());
        for (QTextBlock b = startBlock; b.isValid(); b = b.next()) {
            if (isChecklistBlock(b)) {
                return;
            }
            if (b == endBlock) {
                break;
            }
        }
    }
    const bool isStruck = m_textEdit->isStrikethrough(cursor);
    QTextCharFormat newFmt;
    newFmt.setFontStrikeOut(false);
    newFmt.setProperty(richtext::kCustomStrikeProp, !isStruck);
    m_textEdit->mergeCurrentCharFormat(newFmt);
    m_textEdit->viewport()->update();
    refreshFormatBar();
}

void StickyNote::toggleBulletList() {
    if (!m_textEdit) {
        return;
    }
    QTextCursor cursor = m_textEdit->textCursor();
    const QList<QTextBlock> selected = selectedBlocks(cursor);
    m_textEdit->clearOrphanedListFormat(selected);

    const bool hasChecklist = std::any_of(
        selected.cbegin(), selected.cend(), [](const QTextBlock &b) { return isChecklistBlock(b); });
    if (hasChecklist) {
        setMarkers(cursor, QTextBlockFormat::MarkerType::NoMarker);
    } else if (cursor.currentList() &&
               richtext::isOrderedListFormat(cursor.currentList()->format())) {
        setListOrdered(cursor, false);
    } else if (cursor.currentList()) {
        removeList(cursor);
    } else {
        cursor.createList(newListFormat());
    }
    finishListCommand();
}

void StickyNote::toggleNumberedList() {
    if (!m_textEdit) {
        return;
    }
    QTextCursor cursor = m_textEdit->textCursor();
    const QList<QTextBlock> selected = selectedBlocks(cursor);
    m_textEdit->clearOrphanedListFormat(selected);

    const bool hasChecklist = std::any_of(
        selected.cbegin(), selected.cend(), [](const QTextBlock &b) { return isChecklistBlock(b); });
    if (hasChecklist) {
        setMarkers(cursor, QTextBlockFormat::MarkerType::NoMarker);
        setListOrdered(cursor, true);
    } else if (cursor.currentList() &&
               !richtext::isOrderedListFormat(cursor.currentList()->format())) {
        setListOrdered(cursor, true);
    } else if (cursor.currentList() &&
               richtext::isOrderedListFormat(cursor.currentList()->format())) {
        removeList(cursor);
    } else {
        QTextListFormat listFmt;
        listFmt.setIndent(1);
        richtext::hideNativeOrderedMarker(listFmt, QTextListFormat::ListDecimal);
        cursor.createList(listFmt);
    }
    finishListCommand();
}

void StickyNote::toggleChecklist() {
    if (!m_textEdit) {
        return;
    }
    QTextCursor cursor = m_textEdit->textCursor();
    const QList<QTextBlock> selected = selectedBlocks(cursor);
    m_textEdit->clearOrphanedListFormat(selected);
    const QList<QTextBlock> selectedListItems = selectedListBlocks(cursor);

    const bool allChecklist =
        !selectedListItems.isEmpty() &&
        std::all_of(
            selectedListItems.cbegin(),
            selectedListItems.cend(),
            [](const QTextBlock &b) { return isChecklistBlock(b); });
    if (allChecklist) {
        removeList(cursor);
    } else if (cursor.currentList()) {
        if (richtext::isOrderedListFormat(cursor.currentList()->format())) {
            setListOrdered(cursor, false);
        }
        setMarkers(cursor, QTextBlockFormat::MarkerType::Unchecked);
    } else {
        cursor.createList(newListFormat());
        setMarkers(m_textEdit->textCursor(), QTextBlockFormat::MarkerType::Unchecked);
    }
    finishListCommand();
}

void StickyNote::onCircleDragFinished() {
    m_circleMovedSinceCollapse = true;
    m_dockedCircleRect = circleWindow()->geometry();
    markDirty();
    save();
}

void StickyNote::onCirclePinToggle(bool pinned) {
    const bool wasEffective = effectiveCircleAbove();
    m_pinnedBeforeCollapse.reset();
    if (pinned == m_isPinned && pinned == wasEffective) {
        return;
    }
    m_isPinned = pinned;
    if (m_titleBar) {
        m_titleBar->setPinned(pinned);
    }
    circle()->setPinned(pinned);
    xwm::setAlwaysOnTop(circleWindow(), effectiveCircleAbove());
    if (!m_isCollapsed) {
        xwm::setAlwaysOnTop(this, effectiveNoteAbove());
    }
    syncCircleVisibility(true);
    refreshPinTooltip();
    markDirty();
    save();
}

void StickyNote::lockSizeSlot() {
    lockSize();
}

void StickyNote::ensureExpandedUi() {
    if (m_expandedUiBuilt) {
        return;
    }
    setupUi();
    setupShortcuts();
    m_expandedUiBuilt = true;

    applyExpandedShadow();
    applyTheme(utils::getTheme(m_themeName));

    if (!m_deferredContent.isEmpty()) {
        if (m_deferredContent.trimmed().startsWith(QLatin1Char('<'))) {
            m_textEdit->setHtml(m_deferredContent);
        } else {
            m_textEdit->setPlainText(m_deferredContent);
        }
    }
    m_deferredContent.clear();

    if (m_titleIsDefault) {
        m_title = utils::deriveTitleFromText(m_textEdit->toPlainText());
    }
    refreshTitleDisplay();

    connect(m_textEdit, &QTextEdit::cursorPositionChanged, this, &StickyNote::refreshFormatBar);
    connect(m_textEdit, &QTextEdit::textChanged, this, &StickyNote::refreshFormatBar);
    connect(m_textEdit, &NoteTextEdit::markerToggled, this, &StickyNote::refreshFormatBar);
    connect(
        m_textEdit,
        &QTextEdit::currentCharFormatChanged,
        this,
        [this](const QTextCharFormat &) { refreshFormatBar(); });
    connect(m_textEdit, &QTextEdit::textChanged, this, &StickyNote::onBodyChanged);
    if (m_formatBar && m_formatBar->buttonsBuilt()) {
        refreshFormatBar();
    }

    attachChildFilters(findChildren<QWidget *>());

    if (m_isPinned) {
        m_titleBar->setPinned(true);
    }
    refreshPinTooltip();
    m_titleBar->setTitleEditable(!m_isCollapsed);
}

void StickyNote::setupUi() {
    auto *outer = new QVBoxLayout(this);
    constexpr int g = config::kShadowGutter;
    outer->setContentsMargins(g, g, g, g);
    outer->setSpacing(0);

    m_bgWidget = new QWidget(this);
    m_bgWidget->setObjectName(QStringLiteral("noteBackground"));

    m_bgLayout = new QVBoxLayout(m_bgWidget);
    m_bgLayout->setContentsMargins(0, 0, 0, 0);
    m_bgLayout->setSpacing(0);

    m_titleBar = new note_widgets::TitleBar(m_bgWidget, true, m_isFocused, !m_isFocused);
    m_titleBar->setOnControlsBuilt(
        [this](const QList<QWidget *> &widgets) { attachChildFilters(widgets); });
    m_titleBar->dragHandle()->titleWidget()->setOnEditCreated([this](QWidget *w) {
        if (w) {
            attachChildFilters({w});
        }
    });
    connect(m_titleBar, &note_widgets::TitleBar::pinToggled, this, &StickyNote::onPinToggled);
    connect(
        m_titleBar, &note_widgets::TitleBar::collapseRequested, this, &StickyNote::toggleCollapse);
    connect(m_titleBar, &note_widgets::TitleBar::newNoteRequested, this, [this]() {
        emit newNoteRequested(m_themeName);
    });
    connect(
        m_titleBar, &note_widgets::TitleBar::optionsRequested, this, &StickyNote::showOptionsPanel);
    connect(m_titleBar, &note_widgets::TitleBar::closeRequested, this, &QWidget::close);
    connect(
        m_titleBar, &note_widgets::TitleBar::titleCommitted, this, &StickyNote::onTitleCommitted);
    connect(
        m_titleBar,
        &note_widgets::TitleBar::focusBodyRequested,
        this,
        &StickyNote::focusBodyAfterTitleEdit);
    m_bgLayout->addWidget(m_titleBar);

    m_textEdit = new NoteTextEdit(m_bgWidget);
    m_textEdit->setObjectName(QStringLiteral("noteBody"));
    m_textEdit->setFrameShape(QFrame::NoFrame);
    m_textEdit->setAcceptRichText(true);
    m_textEdit->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_textEdit->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_textEdit->document()->setIndentWidth(config::kListIndentPx);
    m_scrollOverlay = new note_widgets::OverlayScrollBar(m_textEdit, nullptr, true);
    m_bgLayout->addWidget(m_textEdit);

    m_formatBar = new note_widgets::FormatBar(m_bgWidget, true, !m_isFocused);
    m_formatBar->setOnButtonsBuilt([this](const QList<widgets::FloatingButton *> &buttons) {
        QList<QWidget *> widgets;
        widgets.reserve(buttons.size());
        for (auto *btn : buttons) {
            widgets.append(btn);
        }
        attachChildFilters(widgets);
        refreshFormatBar();
    });
    QSizePolicy sp = m_formatBar->sizePolicy();
    sp.setRetainSizeWhenHidden(true);
    m_formatBar->setSizePolicy(sp);
    connect(m_formatBar, &note_widgets::FormatBar::boldClicked, this, &StickyNote::toggleBold);
    connect(m_formatBar, &note_widgets::FormatBar::italicClicked, this, &StickyNote::toggleItalic);
    connect(
        m_formatBar,
        &note_widgets::FormatBar::underlineClicked,
        this,
        &StickyNote::toggleUnderline);
    connect(m_formatBar, &note_widgets::FormatBar::strikeClicked, this, &StickyNote::toggleStrike);
    connect(
        m_formatBar, &note_widgets::FormatBar::bulletClicked, this, &StickyNote::toggleBulletList);
    connect(
        m_formatBar,
        &note_widgets::FormatBar::numberedClicked,
        this,
        &StickyNote::toggleNumberedList);
    connect(
        m_formatBar,
        &note_widgets::FormatBar::checklistClicked,
        this,
        &StickyNote::toggleChecklist);
    if (!m_isFocused) {
        m_formatBar->hide();
    }
    m_bgLayout->addWidget(m_formatBar);

    outer->addWidget(m_bgWidget);
    if (width() > 2 * g && height() > 2 * g) {
        m_bgWidget->resize(width() - 2 * g, height() - 2 * g);
    }

    m_decorator = new NoteDecorator(
        m_bgWidget,
        m_decoratorType,
        m_decoratorOpacity,
        m_decoratorFlipH,
        m_decoratorFlipV,
        m_isCollapsed);
    m_decorator->stackUnder(m_textEdit);
    m_textEdit->viewport()->setAutoFillBackground(false);
    if (isDecorated() && !m_isCollapsed) {
        m_decorator->show();
        updateDecoratorGeometry();
    } else {
        m_decorator->hide();
    }

    m_resizeHint = new widgets::ResizeCornerHint(m_bgWidget);
    updateResizeHintGeometry();

    m_borderOverlay = new widgets::RoundedHairlineOverlay(
        m_bgWidget,
        config::kCornerRadiusPx,
        QColor(),
        this);
    m_borderOverlay->setObjectName(QStringLiteral("noteBorderOverlay"));
}

void StickyNote::setupShortcuts() {
    auto addEditShortcut = [&](const char *key, auto slot) {
        auto *sc = new QShortcut(
            QKeySequence(config::shortcut(QString::fromLatin1(key))), m_textEdit);
        sc->setContext(Qt::WidgetWithChildrenShortcut);
        connect(sc, &QShortcut::activated, this, slot);
    };
    addEditShortcut("bold", &StickyNote::toggleBold);
    addEditShortcut("italic", &StickyNote::toggleItalic);
    addEditShortcut("underline", &StickyNote::toggleUnderline);
    addEditShortcut("strike", &StickyNote::toggleStrike);
    addEditShortcut("bullet", &StickyNote::toggleBulletList);
    addEditShortcut("numbered", &StickyNote::toggleNumberedList);
    addEditShortcut("checklist", &StickyNote::toggleChecklist);

    auto *newSc = new QShortcut(QKeySequence(config::shortcut(QStringLiteral("new_note"))), this);
    newSc->setContext(Qt::WindowShortcut);
    connect(newSc, &QShortcut::activated, this, [this]() {
        emit newNoteRequested(m_themeName);
    });

    auto *closeSc =
        new QShortcut(QKeySequence(config::shortcut(QStringLiteral("close_note"))), this);
    closeSc->setContext(Qt::WindowShortcut);
    connect(closeSc, &QShortcut::activated, this, &QWidget::close);

    m_collapseShortcut =
        new QShortcut(QKeySequence(config::shortcut(QStringLiteral("toggle_collapse"))), this);
    m_collapseShortcut->setContext(Qt::WindowShortcut);
    connect(
        m_collapseShortcut, &QShortcut::activated, this, &StickyNote::toggleCollapseFromKeyboard);

    m_findShortcut = new QShortcut(QKeySequence(config::shortcut(QStringLiteral("find"))), this);
    m_findShortcut->setContext(Qt::WindowShortcut);
    connect(m_findShortcut, &QShortcut::activated, this, &StickyNote::openFindBar);

    m_renameShortcut =
        new QShortcut(QKeySequence(config::shortcut(QStringLiteral("rename_note"))), this);
    m_renameShortcut->setContext(Qt::WindowShortcut);
    connect(m_renameShortcut, &QShortcut::activated, this, [this]() {
        if (m_isCollapsed) {
            return;
        }
        if (!m_isFocused) {
            setBarsFocused(true);
        }
        if (m_titleBar) {
            m_titleBar->startTitleEdit();
        }
    });
}

void StickyNote::setupAutosave() {
    m_autosaveTimer = new QTimer(this);
    m_autosaveTimer->setInterval(config::kAutosaveIntervalMs);
    m_autosaveTimer->setSingleShot(true);
    connect(m_autosaveTimer, &QTimer::timeout, this, &StickyNote::autosaveTick);
}

void StickyNote::attachChildFilters(const QList<QWidget *> &widgets) {
    for (QWidget *child : widgets) {
        if (!child || child == m_borderOverlay) {
            continue;
        }
        child->setMouseTracking(true);
        child->installEventFilter(this);
    }
}

void StickyNote::applyExpandedShadow() {
    prewarmExpandedShadow(devicePixelRatioF());
}

void StickyNote::applyTheme(const config::NoteTheme &theme) {
    if (auto *cw = liveCircleWindow()) {
        if (cw->circle()) {
            cw->circle()->applyTheme(theme);
            cw->circle()->setNoteTitle(m_title);
        }
    }
    if (!m_expandedUiBuilt) {
        return;
    }

    const NoteThemeTokens &tok = noteThemeTokens(theme.bg, theme.title, theme.text);
    if (m_bgWidget && m_bgWidget->styleSheet() != tok.bgQss) {
        m_bgWidget->setStyleSheet(tok.bgQss);
    }
    if (m_borderOverlay) {
        m_borderOverlay->setColor(theme::noteHairlineColor(tok.isDark));
    }
    if (m_resizeHint) {
        m_resizeHint->setColor(tok.isDark ? QColor(255, 255, 255) : QColor(0, 0, 0));
    }
    if (m_titleBar) {
        m_titleBar->applyColors(
            theme.title, tok.btnColor, tok.hoverOverlay, tok.isDark, theme.bg);
    }
    if (m_formatBar) {
        m_formatBar->applyColors(
            theme.bg,
            tok.toolbarInactiveColor,
            tok.isDark,
            tok.sepColor,
            tok.toolbarActiveColor);
    }
    m_findBarTheme = FindBarTheme{
        theme.bg,
        theme.text,
        tok.btnColor,
        tok.isDark,
        tok.sepColor,
    };
    if (m_findBar) {
        m_findBar->applyColors(
            theme.bg, theme.text, tok.btnColor, tok.isDark, tok.sepColor);
        if (m_findBar->isVisible() && !m_findMatches.isEmpty()) {
            applyFindHighlights(false);
        }
    }
    if (m_textEdit) {
        QPalette textPal = m_textEdit->palette();
        const QColor inkColor(theme.text);
        textPal.setColor(QPalette::Text, inkColor);
        textPal.setColor(QPalette::WindowText, inkColor);
        textPal.setColor(QPalette::PlaceholderText, inkColor);
        if (m_textEdit->palette() != textPal) {
            m_textEdit->setPalette(textPal);
        }
        if (m_textEdit->styleSheet() != tok.textQss) {
            m_textEdit->setStyleSheet(tok.textQss);
        }
        m_textEdit->setListMarkerColor(theme.text, theme.bg);
    }
    if (m_scrollOverlay) {
        m_scrollOverlay->applyColors(tok.thumb, tok.thumbHover, tok.thumbPressed);
    }
    applyNoteFont();
}

void StickyNote::applyNoteFont() {
    if (!m_textEdit) {
        return;
    }
    const QFont font = noteFont(m_fontSize);
    if (m_textEdit->font() != font) {
        m_textEdit->setFont(font);
    }
}

void StickyNote::refreshTitleDisplay() {
    if (m_titleBar) {
        m_titleBar->setTitleText(m_title);
    }
    if (auto *cw = liveCircleWindow()) {
        if (cw->circle()) {
            cw->circle()->setNoteTitle(m_title);
        }
    }
}

void StickyNote::refreshPinTooltip() {
    if (!m_titleBar) {
        return;
    }
    m_titleBar->setAutoCollapseHint(m_autoCollapseOnBlur && !m_keepOnDesktop);
}

void StickyNote::markDirty(bool debounce) {
    m_isDirty = true;
    if (m_autosaveTimer && !m_autosaveTimer->isActive()) {
        m_autosaveTimer->start();
    }
    if (debounce && m_saveDebounce && !m_isBeingDeleted) {
        m_saveDebounce->start();
    }
}

bool StickyNote::isFormatBarAllowed(std::optional<int> width) const {
    const int noteWidth = width.has_value() ? *width : effectiveNoteRect().width();
    const int threshold = static_cast<int>(std::lround(defaultNoteSize().width() * 2.0 / 3.0));
    return noteWidth > threshold;
}

void StickyNote::syncFormatBarVisibility(std::optional<int> width) {
    if (!m_formatBar) {
        return;
    }
    const bool allowed = isFormatBarAllowed(width);
    QSizePolicy sp = m_formatBar->sizePolicy();
    if (sp.retainSizeWhenHidden() != allowed) {
        sp.setRetainSizeWhenHidden(allowed);
        m_formatBar->setSizePolicy(sp);
    }
    const bool shouldShow = allowed && m_isFocused && !m_isCollapsed;
    if (m_formatBar->isHidden() == shouldShow) {
        m_formatBar->setVisible(shouldShow);
        if (shouldShow) {
            m_formatBar->raise();
            if (m_resizeHint && m_resizeHint->isVisible()) {
                m_resizeHint->raise();
            }
        }
    }
}

void StickyNote::setBarsFocused(bool focused, std::optional<int> width) {
    m_isFocused = focused;
    if (focused) {
        m_circleHideTimer->stop();
    } else {
        m_activatedByClick = false;
    }
    if (m_isCollapsed) {
        if (m_resizeHint) {
            m_resizeHint->setFocused(false);
            m_resizeHint->setHovered(false);
        }
        return;
    }
    if (auto *cw = liveCircleWindow()) {
        if (cw->circle()) {
            cw->circle()->setNoteFocused(focused);
        }
    }
    syncCircleVisibility(!focused);
    if (m_titleBar) {
        m_titleBar->setFocused(focused);
    }
    syncFormatBarVisibility(width);
    if (m_resizeHint) {
        m_resizeHint->setFocused(focused);
    }
    updateDecoratorGeometry();
}

void StickyNote::updateCompactHeader(std::optional<int> width) {
    if (!m_titleBar) {
        return;
    }
    const int noteW = width.has_value() ? *width : effectiveNoteRect().width();
    const int barW = noteW - 2 * config::kShadowGutter;
    m_titleBar->setCompact(barW < config::kTitleBarCompactWidth);
}

void StickyNote::updateResizeHintGeometry() {
    if (!m_resizeHint || !m_bgWidget) {
        return;
    }
    constexpr int g = config::kShadowGutter;
    int bgW = width() - 2 * g;
    int bgH = height() - 2 * g;
    if (bgW <= 0) {
        bgW = m_bgWidget->width();
    }
    if (bgH <= 0) {
        bgH = m_bgWidget->height();
    }
    const int hw = m_resizeHint->width();
    const int hh = m_resizeHint->height();
    m_resizeHint->move(std::max(0, bgW - hw), std::max(0, bgH - hh));
    if (m_resizeHint->isVisible()) {
        m_resizeHint->raise();
    }
}

void StickyNote::updateDecoratorGeometry() {
    if (!m_decorator || !m_bgWidget) {
        return;
    }
    if (!isDecorated() || m_isCollapsed) {
        m_decorator->hide();
        return;
    }

    constexpr int margin = config::kDecoratorEdgeMarginPx;
    const int bgW = m_bgWidget->width();
    const int bgH = m_bgWidget->height();
    const int availW = std::max(20, bgW - 2 * margin);
    const int availH = std::max(20, bgH - 2 * margin);

    const int maxBoxW = std::min(availW, std::max(40, static_cast<int>(bgW * m_decoratorSize)));
    const int maxBoxH = std::min(availH, std::max(40, static_cast<int>(bgH * m_decoratorSize)));

    double ar = m_decorator->aspectRatio();
    if (ar <= 0.0) {
        ar = 1.0;
    }

    int w = 0;
    int h = 0;
    if (maxBoxW / ar <= maxBoxH) {
        w = maxBoxW;
        h = std::max(20, static_cast<int>(std::lround(w / ar)));
    } else {
        h = maxBoxH;
        w = std::max(20, static_cast<int>(std::lround(h * ar)));
    }
    w = std::min(w, availW);
    h = std::min(h, availH);

    const QString &a = m_decoratorAnchor;

    int x = 0;
    if (a == QLatin1String("top_left") || a == QLatin1String("middle_left") ||
        a == QLatin1String("bottom_left")) {
        x = std::min(margin, std::max(0, bgW - w));
    } else if (a == QLatin1String("top_center") || a == QLatin1String("center") ||
               a == QLatin1String("bottom_center")) {
        x = std::max(0, (bgW - w) / 2);
    } else {
        x = std::max(0, bgW - w - margin);
    }

    int y = 0;
    if (a == QLatin1String("top_left") || a == QLatin1String("top_center") ||
        a == QLatin1String("top_right")) {
        y = std::min(margin, std::max(0, bgH - h));
    } else if (a == QLatin1String("middle_left") || a == QLatin1String("center") ||
               a == QLatin1String("middle_right")) {
        y = std::max(0, (bgH - h) / 2);
    } else {
        y = std::max(0, bgH - h - margin);
    }

    const QRect targetGeo(x, y, w, h);
    if (!m_lastDecoratorGeo.has_value() || *m_lastDecoratorGeo != targetGeo) {
        m_lastDecoratorGeo = targetGeo;
        m_decorator->setGeometry(targetGeo);
    }
    if (m_decorator->isHidden()) {
        if (m_textEdit) {
            m_decorator->stackUnder(m_textEdit);
        }
        if (m_findBar && !m_findBar->isHidden()) {
            m_findBar->raise();
        }
        if (m_formatBar && !m_formatBar->isHidden()) {
            m_formatBar->raise();
        }
        m_decorator->show();
    }
}

QRect StickyNote::availableRectAt(const QPoint &globalPos) const {
    QScreen *scr = QApplication::screenAt(globalPos);
    if (!scr) {
        scr = screen() ? screen() : QApplication::primaryScreen();
    }
    if (!scr) {
        return QRect(0, 0, 1920, 1080);
    }
    return utils::availableScreenGeometry(scr);
}

QRect StickyNote::effectiveNoteRect() const {
    const QWindow *wh = windowHandle();
    if (isVisible() && wh) {
        const QRect whGeo = wh->geometry();
        if (whGeo.isValid() && !whGeo.isEmpty()) {
            return QRect(whGeo.topLeft(), size());
        }
    }
    return geometry();
}

QRect StickyNote::restoredCircleRect() const {
    const QRect current = geometry();
    if (current.size() == circleWindowSize()) {
        return clampCircleWindowToAvailable(current, availableRectAt(current.center()));
    }
    return circleRectForExpanded(current, availableRectAt(current.center()), m_circleAnchor);
}

void StickyNote::restoreCollapsedCircleGeometry(const QByteArray &geometryData) {
    auto *cw = circleWindow();
    std::optional<QRect> restored = utils::decodeSavedGeometry(geometryData);
    if (!restored.has_value() && !geometryData.isEmpty()) {
        if (const auto futureBa = utils::isFutureSavedGeometry(geometryData)) {
            cw->setMinimumSize(1, 1);
            cw->setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
            if (cw->restoreGeometry(*futureBa)) {
                restored = cw->geometry();
            }
            cw->setFixedSize(circleWindowSize());
        }
    }

    QRect target;
    if (restored.has_value() && restored->isValid() && !restored->isEmpty()) {
        QScreen *scr = utils::screenForRect(*restored, screen());
        const QRect avail =
            scr ? utils::availableScreenGeometry(scr) : availableRectAt(restored->center());
        if (restored->size() == circleWindowSize()) {
            target = clampCircleWindowToAvailable(*restored, avail);
        } else {
            m_preCollapseRect = utils::clampRectToAvailable(*restored, avail);
            m_expandedSize = m_preCollapseRect->size();
            m_preCollapseSize = m_expandedSize;
            target = circleRectForExpanded(*m_preCollapseRect, avail);
        }
    } else {
        const QRect current = geometry();
        target = circleRectForExpanded(current, availableRectAt(current.center()));
    }

    cw->setGeometry(target);
    m_collapseTarget = target;
    m_dockedCircleRect = target;
}

void StickyNote::syncWmAboveState() {
    m_initialMapPrepared = false;
    m_initialCirclePrepared = false;
    if (!m_isCollapsed && isVisible()) {
        xwm::setAlwaysOnTop(this, effectiveNoteAbove());
        if (!m_decoratorPicker.isNull() && m_decoratorPicker->isVisible()) {
            xwm::setAlwaysOnTop(m_decoratorPicker.data(), effectiveNoteAbove());
        }
    }
    if (auto *cw = liveCircleWindow(); cw && cw->isVisible()) {
        xwm::setAlwaysOnTop(cw, effectiveCircleAbove());
    }
}

bool StickyNote::willAutoCollapseOnBlur() const {
    return m_autoCollapseOnBlur && !m_isPinned && !m_keepOnDesktop;
}

bool StickyNote::shouldHideCircleWhenUnfocused() const {
    return m_autoCollapseOnBlur && m_keepOnDesktop && !m_isPinned;
}

bool StickyNote::shouldShowExpandedCircle() const {
    if (m_isCollapsed || m_isClosing || m_isBeingDeleted || m_isTransitioning ||
        m_awaitingInitialPlacement || !isVisible() || isMinimized()) {
        return false;
    }
    if (!shouldHideCircleWhenUnfocused()) {
        return true;
    }
    return m_isFocused || isCircleInteractionActive();
}

void StickyNote::showExpandedCircleNoActivate() {
    if (auto *cw = liveCircleWindow()) {
        const bool placeBehind = !effectiveCircleAbove() && !m_isFocused && !isActiveWindow();
        xwm::showWithoutActivating(cw, placeBehind);
    }
}

void StickyNote::syncCircleVisibility(bool allowDefer) {
    if (m_isCollapsed || m_isBeingDeleted || m_isClosing || m_isTransitioning) {
        return;
    }
    auto *cw = liveCircleWindow();
    if (!isVisible() || isMinimized()) {
        m_circleHideTimer->stop();
        if (cw && cw->isVisible()) {
            cw->hideFromNote();
        }
        return;
    }
    if (shouldShowExpandedCircle()) {
        m_circleHideTimer->stop();
        if (!cw || !cw->isVisible()) {
            syncCircleToNote(true);
        }
        return;
    }
    if (!cw || !cw->isVisible()) {
        m_circleHideTimer->stop();
        return;
    }
    if (allowDefer && cw->circle() && cw->circle()->isPointerOverCircle()) {
        m_circleHideTimer->start();
        return;
    }
    m_circleHideTimer->stop();
    cw->hideFromNote();
}

void StickyNote::raiseExpandedPair() {
    if (m_isCollapsed || !isVisible()) {
        return;
    }
    raise();
    if (auto *cw = liveCircleWindow(); cw && cw->isVisible()) {
        cw->raise();
    }
    if (!m_decoratorPicker.isNull() && m_decoratorPicker->isVisible()) {
        m_decoratorPicker->raise();
    }
}

void StickyNote::syncCircleToNote(bool show) {
    if (m_isCollapsed || m_awaitingInitialPlacement) {
        return;
    }
    const QRect noteRect = effectiveNoteRect();
    const bool wantVisible = show && shouldShowExpandedCircle();
    auto *cw = liveCircleWindow();
    if (!cw) {
        if (!wantVisible && (shouldHideCircleWhenUnfocused() && !m_isFocused)) {
            return;
        }
        cw = circleWindow();
    }
    if (!wantVisible && m_lastSyncedNoteRect.has_value() && *m_lastSyncedNoteRect == noteRect) {
        return;
    }
    m_lastSyncedNoteRect = noteRect;
    const QRect avail = availableRectAt(noteRect.center());
    const QString anchor = chooseCollapseAnchor(noteRect, avail, m_circleAnchor);
    const QRect target = circleRectForExpanded(noteRect, avail, anchor);
    m_collapseTarget = target;
    m_dockedCircleRect = target;
    if (cw->size() != target.size()) {
        cw->setGeometry(target);
    } else if (cw->pos() != target.topLeft()) {
        cw->move(target.topLeft());
    }
    if (wantVisible && !m_isClosing && !m_isTransitioning) {
        if (!cw->isVisible()) {
            const bool alreadyPrepared = m_initialCirclePrepared && cw->pos() == m_initialCirclePos;
            m_initialCirclePrepared = false;
            if (!alreadyPrepared) {
                xwm::prepareWindowForMap(
                    cw,
                    xwm::MapPrepareOptions{
                        .above = effectiveCircleAbove(),
                        .skipTaskbar = true,
                        .markPosition = true,
                        .forgetGravity = true,
                    });
            }
            showExpandedCircleNoActivate();
        }
        if (m_isFocused || isActiveWindow()) {
            raiseExpandedPair();
        }
    }
}

void StickyNote::pinForCollapse() {
    const bool above = effectiveCircleAbove();
    circle()->setPinned(above);
    if (circleWindow()->isVisible()) {
        xwm::setAlwaysOnTop(circleWindow(), above);
    }
    markDirty();
}

void StickyNote::applyExpandedGeometry(const QRect &target) {
    if (target.size() != size()) {
        m_relockTimer->stop();
        m_sizeUnlocked = false;
        setMinimumSize(config::kMinNoteWidth, config::kMinNoteHeight);
        setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
        setGeometry(target);
        lockSize(target.width(), target.height());
    } else {
        move(target.topLeft());
    }
    if (QWindow *wh = windowHandle()) {
        wh->setPosition(target.topLeft());
    }
}

void StickyNote::showCircleWindow(const QRect &target, bool activate) {
    auto *cw = circleWindow();
    cw->setGeometry(target);
    m_circleMovedSinceCollapse = false;
    circle()->setCollapsed(true);
    circle()->setEnabled(true);
    const bool above = effectiveCircleAbove();
    circle()->setPinned(above);
    xwm::prepareWindowForMap(
        cw,
        xwm::MapPrepareOptions{
            .above = above,
            .skipTaskbar = effectiveCircleSkipTaskbar(),
            .markPosition = true,
            .forgetGravity = true,
        });
    if (activate) {
        cw->show();
        cw->raise();
        cw->activateWindow();
        circle()->setFocus(Qt::OtherFocusReason);
    } else {
        xwm::showWithoutActivating(cw, !above);
    }
    pinForCollapse();
}

void StickyNote::scheduleCollapsedSurfaceRelease() {
    QPointer<StickyNote> self(this);
    QTimer::singleShot(0, this, [self]() {
        if (!self || !self->m_isCollapsed || self->isVisible() ||
            self->m_isClosing || self->m_isBeingDeleted || self->m_isTransitioning) {
            return;
        }
        if (self->windowHandle()) {
            self->destroy(true, true);
        }
    });
}

void StickyNote::collapse() {
    if (m_isCollapsed) {
        return;
    }
    m_initialMapPrepared = false;
    m_initialCirclePrepared = false;
    cancelInitialPlacementWait();
    m_blurCollapseTimer->stop();
    m_circleHideTimer->stop();
    m_systemMoveTimer->stop();
    m_systemMoveActive = false;
    clearPendingDrag();
    if (m_sizeUnlocked) {
        lockSize();
    }
    closeOptionsPanel();
    closeDecoratorPicker();
    closeFindBar(false);

    m_isRestoring = false;
    m_geometryToRestore.clear();
    m_isTransitioning = true;

    const auto *liveCw = liveCircleWindow();
    const bool wasActive = isActiveWindow() || (liveCw && liveCw->isActiveWindow());
    m_expandedSize = size();
    m_preCollapseSize = m_expandedSize;
    m_preCollapseRect = effectiveNoteRect();
    m_circleMovedSinceCollapse = false;
    QWidget *fw = QApplication::focusWidget();
    m_focusBeforeCollapse = (fw && fw->window() == this) ? fw : nullptr;
    m_pinnedBeforeCollapse = m_isPinned;

    if (m_titleBar) {
        m_titleBar->setTitleEditable(false);
    }
    m_isCollapsed = true;
    m_lastSyncedNoteRect.reset();
    if (m_resizeHint) {
        m_resizeHint->setFocused(false);
        m_resizeHint->setHovered(false);
    }

    if (auto *cw = liveCircleWindow(); cw && cw->isVisible()) {
        const QRect target = cw->geometry();
        m_collapseTarget = target;
        m_dockedCircleRect = target;
        cw->circle()->setCollapsed(true);
        const bool above = effectiveCircleAbove();
        cw->circle()->setPinned(above);
        xwm::setAlwaysOnTop(cw, above);
        xwm::setSkipTaskbar(cw, effectiveCircleSkipTaskbar());
        if (above) {
            cw->raise();
        }
        if (wasActive) {
            cw->activateWindow();
            cw->circle()->setFocus(Qt::OtherFocusReason);
        }
    } else {
        const QRect avail = availableRectAt(m_preCollapseRect->center());
        QRect target;
        if (m_dockedCircleRect.has_value()) {
            target = clampCircleWindowToAvailable(*m_dockedCircleRect, avail);
        } else {
            const QString anchor =
                chooseCollapseAnchor(*m_preCollapseRect, avail, m_circleAnchor);
            target = circleRectForExpanded(*m_preCollapseRect, avail, anchor);
        }
        m_collapseTarget = target;
        m_dockedCircleRect = target;
        showCircleWindow(target, wasActive);
    }
    hide();
    scheduleCollapsedSurfaceRelease();
    markDirty();
    m_isTransitioning = false;
}

void StickyNote::expand() {
    if (!m_isCollapsed) {
        return;
    }
    m_initialMapPrepared = false;
    m_initialCirclePrepared = false;
    cancelInitialPlacementWait();
    m_isRestoring = false;
    m_geometryToRestore.clear();
    m_isTransitioning = true;

    ensureExpandedUi();
    auto *cw = circleWindow();
    const QRect circleOuter = cw->geometry();
    const QRect avail = availableRectAt(circleOuter.center());

    QRect target;
    if (m_preCollapseRect.has_value() && !m_circleMovedSinceCollapse) {
        target = utils::clampRectToAvailable(*m_preCollapseRect, avail);
    } else {
        const QString anchor = chooseExpandAnchor(circleOuter, m_preCollapseSize, avail);
        m_circleAnchor = anchor;
        target = expandedRectForCircle(circleOuter, m_preCollapseSize, avail, anchor);
    }

    if (m_pinnedBeforeCollapse.has_value()) {
        m_isPinned = *m_pinnedBeforeCollapse;
        m_pinnedBeforeCollapse.reset();
    }
    m_titleBar->setPinned(m_isPinned);
    circle()->setPinned(m_isPinned);

    m_dockedCircleRect = circleOuter;
    m_lastExpandedPos = target.topLeft();
    m_isCollapsed = false;
    m_lastSyncedNoteRect.reset();
    m_expandedSize = target.size();
    m_preCollapseSize = target.size();
    circle()->setCollapsed(false);
    circle()->setNoteFocused(true);

    applyExpandedGeometry(target);
    m_initialPosition = pos();
    m_titleBar->setTitleEditable(true);
    updateCompactHeader();
    m_activatedByClick = true;
    setBarsFocused(true);

    constexpr int g = config::kShadowGutter;
    const QRect visTarget = target.adjusted(g, g, -g, -g);
    const QRect visCircle = circleOuter.adjusted(g, g, -g, -g);
    if (visTarget.intersects(visCircle)) {
        syncCircleToNote(false);
    } else {
        m_collapseTarget = circleOuter;
    }

    if (cw->isVisible()) {
        xwm::setAlwaysOnTop(cw, effectiveCircleAbove());
        xwm::setSkipTaskbar(cw, true);
    } else {
        xwm::prepareWindowForMap(
            cw,
            xwm::MapPrepareOptions{
                .above = effectiveCircleAbove(),
                .skipTaskbar = true,
                .markPosition = true,
                .forgetGravity = true,
            });
        showExpandedCircleNoActivate();
    }

    xwm::prepareWindowForMap(
        this,
        xwm::MapPrepareOptions{
            .above = effectiveNoteAbove(),
            .skipTaskbar = m_hideFromDock,
            .markPosition = true,
        });
    show();
    raiseExpandedPair();
    activateWindow();

    QWidget *targetFocus = m_focusBeforeCollapse.data();
    m_focusBeforeCollapse.clear();
    if (targetFocus && targetFocus->window() == this && targetFocus->isVisible()) {
        targetFocus->setFocus(Qt::OtherFocusReason);
    } else if (m_textEdit->isVisible()) {
        m_textEdit->setFocus(Qt::OtherFocusReason);
    }
    markDirty();
    m_isTransitioning = false;
}

QSize StickyNote::savedExpandedSize() {
    if (m_isCollapsed) {
        return m_expandedSize;
    }
    m_expandedSize = effectiveNoteRect().size();
    return m_expandedSize;
}

void StickyNote::connectFocusTracking() {
    if (m_focusSignalConnected || m_isBeingDeleted || !qApp) {
        return;
    }
    connect(qApp, &QApplication::focusWindowChanged, this, &StickyNote::onAppFocusWindowChanged);
    m_focusSignalConnected = true;
}

void StickyNote::disconnectFocusTracking() {
    if (!m_focusSignalConnected) {
        return;
    }
    m_focusSignalConnected = false;
    if (qApp) {
        disconnect(qApp, &QApplication::focusWindowChanged, this, &StickyNote::onAppFocusWindowChanged);
    }
}

QList<QWidget *> StickyNote::ownedRoots() const {
    QList<QWidget *> roots;
    roots.append(const_cast<StickyNote *>(this));
    if (auto *cw = liveCircleWindow()) {
        roots.append(cw);
    }
    if (!m_optionsPanel.isNull()) {
        roots.append(m_optionsPanel.data());
    }
    if (!m_decoratorPicker.isNull()) {
        roots.append(m_decoratorPicker.data());
    }
    return roots;
}

bool StickyNote::widgetBelongsToNote(QWidget *widget) const {
    if (!widget) {
        return false;
    }
    const QList<QWidget *> owned = ownedRoots();
    for (QWidget *curr = widget; curr != nullptr; curr = curr->parentWidget()) {
        if (owned.contains(curr)) {
            return true;
        }
    }
    return false;
}

bool StickyNote::windowBelongsToNote(QWindow *qwindow) const {
    if (!qwindow) {
        return false;
    }
    QList<QWindow *> ownedHandles;
    for (QWidget *root : ownedRoots()) {
        if (QWindow *wh = root->windowHandle()) {
            ownedHandles.append(wh);
        }
    }
    for (QWindow *curr = qwindow; curr != nullptr; curr = curr->transientParent()) {
        if (ownedHandles.contains(curr)) {
            return true;
        }
    }
    return false;
}

bool StickyNote::widgetBelongsToCircle(QWidget *widget) const {
    auto *cw = liveCircleWindow();
    if (!widget || !cw) {
        return false;
    }
    for (QWidget *curr = widget; curr != nullptr; curr = curr->parentWidget()) {
        if (curr == cw) {
            return true;
        }
    }
    return false;
}

bool StickyNote::isCircleInteractionActive() const {
    auto *cw = liveCircleWindow();
    if (!cw || !cw->isVisible()) {
        return false;
    }
    if (cw->isActiveWindow()) {
        return true;
    }
    widgets::WashiMenu *ctxMenu = nullptr;
    if (cw->circle()) {
        if (cw->circle()->isInteractionActive()) {
            return true;
        }
        ctxMenu = cw->circle()->contextMenu();
    }
    if (QWidget *popup = QApplication::activePopupWidget()) {
        if (popup == ctxMenu || widgetBelongsToCircle(popup)) {
            return true;
        }
    }
    if (QWindow *circleHandle = cw->windowHandle()) {
        QWindow *fw = qApp ? qApp->focusWindow() : nullptr;
        for (QWindow *curr = fw; curr != nullptr; curr = curr->transientParent()) {
            if (curr == circleHandle) {
                return true;
            }
        }
    }
    return false;
}

bool StickyNote::hasVisibleInspectorOrMenu() const {
    return (!m_optionsPanel.isNull() && m_optionsPanel->isVisible()) ||
           (!m_decoratorPicker.isNull() && m_decoratorPicker->isVisible());
}

bool StickyNote::isFocusWithinNoteFamily() const {
    if (isActiveWindow()) {
        return true;
    }
    if (auto *cw = liveCircleWindow(); cw && cw->isActiveWindow()) {
        return true;
    }
    if (!m_optionsPanel.isNull() && m_optionsPanel->isVisible()) {
        return true;
    }
    if (!m_decoratorPicker.isNull() && m_decoratorPicker->isVisible()) {
        return true;
    }
    if (widgetBelongsToNote(QApplication::activePopupWidget())) {
        return true;
    }
    if (widgetBelongsToNote(QApplication::activeModalWidget())) {
        return true;
    }
    if (widgetBelongsToNote(QApplication::activeWindow())) {
        return true;
    }
    if (QWindow *fw = (qApp ? qApp->focusWindow() : nullptr); fw && windowBelongsToNote(fw)) {
        return true;
    }
    return false;
}

bool StickyNote::isActivelyResizingOrMoving() const {
    if (m_isResizing || m_dragPending || m_isDragging || m_systemMoveActive) {
        return true;
    }
    if (m_sizeUnlocked) {
        const auto elapsed =
            std::chrono::steady_clock::now() - m_lastResizeEventTs;
        if (elapsed < std::chrono::milliseconds(150)) {
            return true;
        }
    }
    return false;
}

bool StickyNote::shouldAutoCollapseOnBlur() const {
    return m_autoCollapseOnBlur && !m_isPinned && !m_keepOnDesktop && !m_isCollapsed &&
           !m_isBeingDeleted && !m_isClosing && !m_isTransitioning && isVisible() &&
           !isMinimized() && !isActivelyResizingOrMoving() && !isFocusWithinNoteFamily();
}

void StickyNote::scheduleBlurCollapse() {
    if (!m_autoCollapseOnBlur || m_isPinned || m_keepOnDesktop || m_isCollapsed ||
        m_isBeingDeleted || m_isClosing || m_isTransitioning || !isVisible() || isMinimized()) {
        return;
    }
    m_blurCollapseTimer->start();
}

void StickyNote::cancelInitialPlacementWait() {
    m_awaitingInitialPlacement = false;
    m_initialPlacementMoved = false;
    m_initialPlacementPainted = false;
    if (m_initialPlacementTimer) {
        m_initialPlacementTimer->stop();
    }
}

void StickyNote::maybeFinishInitialPlacement() {
    if (m_awaitingInitialPlacement && m_initialPlacementMoved && m_initialPlacementPainted) {
        m_initialPlacementTimer->start(0);
    }
}

void StickyNote::applyRestoredGeometry(const QByteArray &geo) {
    const QPointer<StickyNote> self(this);
    m_applyingRestoredGeometry = true;
    if (!m_isRestoring || !isVisible() || m_isResizing || m_isDragging || m_sizeUnlocked) {
        m_applyingRestoredGeometry = false;
        m_isRestoring = false;
        return;
    }
    if (m_isCollapsed) {
        if (m_initialPosition.has_value()) {
            move(*m_initialPosition);
        }
        m_applyingRestoredGeometry = false;
        m_isRestoring = false;
        return;
    }
    if (!geo.isEmpty()) {
        if (const auto decoded = utils::decodeSavedGeometry(geo)) {
            QRect target(
                decoded->x(),
                decoded->y(),
                std::max(config::kMinNoteWidth, decoded->width()),
                std::max(config::kMinNoteHeight, decoded->height()));
            QScreen *scr = utils::screenForRect(target, screen());
            const QRect available = utils::availableScreenGeometry(scr);
            if (available.isValid() && !available.isEmpty()) {
                target = utils::clampRectToAvailable(target, available);
            }
            if (geometry() == target) {
                m_initialPosition = pos();
                m_applyingRestoredGeometry = false;
                m_isRestoring = false;
                return;
            }
        }
    }
    setMinimumSize(config::kMinNoteWidth, config::kMinNoteHeight);
    setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
    if (!geo.isEmpty()) {
        if (utils::restoreFramelessGeometry(
                this, geo, config::kMinNoteWidth, config::kMinNoteHeight)) {
            m_initialPosition = pos();
        }
    }
    lockSize();
    if (!self) {
        return;
    }
    syncCircleToNote(isVisible());
    if (!self) {
        return;
    }
    m_applyingRestoredGeometry = false;
    m_isRestoring = false;
}

void StickyNote::closeDecoratorPicker() {
    m_decoratorPickerActive = false;
    if (!m_decoratorPicker.isNull()) {
        QWidget *old = m_decoratorPicker.data();
        m_decoratorPicker.clear();
        old->close();
    }
}

note_widgets::FindBar *StickyNote::ensureFindBar() {
    ensureExpandedUi();
    if (m_findBar) {
        return m_findBar;
    }
    auto *bar = new note_widgets::FindBar(m_bgWidget);
    connect(
        bar,
        &note_widgets::FindBar::queryChanged,
        this,
        [this](const QString &) { refreshFindMatches(true); });
    connect(bar, &note_widgets::FindBar::findNextRequested, this, &StickyNote::findNext);
    connect(bar, &note_widgets::FindBar::findPreviousRequested, this, &StickyNote::findPrevious);
    connect(bar, &note_widgets::FindBar::closeRequested, this, [this]() { closeFindBar(true); });
    bar->hide();
    m_bgLayout->insertWidget(1, bar);

    bar->setMouseTracking(true);
    bar->installEventFilter(this);
    attachChildFilters(bar->findChildren<QWidget *>());

    if (m_findBarTheme.has_value()) {
        bar->applyColors(
            m_findBarTheme->bg,
            m_findBarTheme->textColor,
            m_findBarTheme->btnColor,
            m_findBarTheme->isDark,
            m_findBarTheme->sepColor);
    }
    m_findBar = bar;
    return bar;
}

void StickyNote::refreshFindMatches(bool scrollToMatch) {
    if (!m_findBar || !m_textEdit) {
        return;
    }
    const QString query = m_findBar->query();
    if (query.isEmpty()) {
        m_findMatches.clear();
        m_findCurrentIndex = -1;
        m_textEdit->setExtraSelections({});
        m_findBar->setMatchStatus(0, 0, false);
        return;
    }

    QTextDocument *doc = m_textEdit->document();
    QList<QPair<int, int>> matches;
    int pos = 0;
    while (true) {
        const QTextCursor found = doc->find(query, pos);
        if (found.isNull()) {
            break;
        }
        const int start = found.selectionStart();
        const int end = found.selectionEnd();
        if (end <= start) {
            break;
        }
        matches.append({start, end});
        pos = end;
    }

    m_findMatches = std::move(matches);
    if (m_findMatches.isEmpty()) {
        m_findCurrentIndex = -1;
    } else {
        int idx = 0;
        for (int i = 0; i < m_findMatches.size(); ++i) {
            if (m_findMatches.at(i).first >= m_findAnchorPos) {
                idx = i;
                break;
            }
        }
        m_findCurrentIndex = idx;
    }
    applyFindHighlights(scrollToMatch);
}

void StickyNote::applyFindHighlights(bool scrollToMatch) {
    if (!m_findBar || !m_textEdit) {
        return;
    }
    const bool isDark = utils::isDarkColor(utils::getTheme(m_themeName).bg);
    QTextCharFormat activeFmt;
    QTextCharFormat inactiveFmt;
    if (isDark) {
        activeFmt.setBackground(QColor(QStringLiteral("#F59E0B")));
        activeFmt.setForeground(QColor(QStringLiteral("#1a1a1a")));
        inactiveFmt.setBackground(QColor(255, 193, 7, 70));
        inactiveFmt.setForeground(QColor(QStringLiteral("#ffffff")));
    } else {
        activeFmt.setBackground(QColor(QStringLiteral("#C65102")));
        activeFmt.setForeground(QColor(QStringLiteral("#ffffff")));
        inactiveFmt.setBackground(QColor(230, 115, 0, 90));
        inactiveFmt.setForeground(QColor(QStringLiteral("#1a1a1a")));
    }

    QTextDocument *doc = m_textEdit->document();
    QList<QTextEdit::ExtraSelection> extraSelections;
    extraSelections.reserve(m_findMatches.size());
    for (int i = 0; i < m_findMatches.size(); ++i) {
        const auto &span = m_findMatches.at(i);
        QTextEdit::ExtraSelection sel;
        QTextCursor cur(doc);
        cur.setPosition(span.first);
        cur.setPosition(span.second, QTextCursor::KeepAnchor);
        sel.cursor = cur;
        sel.format = (i == m_findCurrentIndex) ? activeFmt : inactiveFmt;
        extraSelections.append(sel);
    }
    m_textEdit->setExtraSelections(extraSelections);

    const int total = static_cast<int>(m_findMatches.size());
    const int current = (total > 0 && m_findCurrentIndex >= 0) ? (m_findCurrentIndex + 1) : 0;
    m_findBar->setMatchStatus(current, total, !m_findBar->query().isEmpty());

    if (scrollToMatch && m_findCurrentIndex >= 0 && m_findCurrentIndex < total) {
        const auto &span = m_findMatches.at(m_findCurrentIndex);
        QTextCursor cur = m_textEdit->textCursor();
        cur.setPosition(span.second);
        m_textEdit->setTextCursor(cur);
        m_textEdit->ensureCursorVisible();
        cur.setPosition(span.first);
        m_textEdit->setTextCursor(cur);
        m_textEdit->ensureCursorVisible();
    }
}

QList<QTextBlock> StickyNote::selectedBlocks(const QTextCursor &cursor) const {
    QList<QTextBlock> blocks;
    if (!m_textEdit) {
        return blocks;
    }
    const QTextDocument *doc = m_textEdit->document();
    const int start = cursor.selectionStart();
    const int end = cursor.selectionEnd();
    const QTextBlock first = doc->findBlock(start);
    const QTextBlock last = doc->findBlock(std::max(start, end - 1));
    for (QTextBlock b = first; b.isValid(); b = b.next()) {
        blocks.append(b);
        if (b == last) {
            break;
        }
    }
    return blocks;
}

QList<QTextBlock> StickyNote::selectedListBlocks(const QTextCursor &cursor) const {
    QList<QTextBlock> blocks;
    for (const QTextBlock &b : selectedBlocks(cursor)) {
        if (b.textList() != nullptr) {
            blocks.append(b);
        }
    }
    return blocks;
}

void StickyNote::setMarkers(const QTextCursor &cursor, QTextBlockFormat::MarkerType marker) {
    QTextBlockFormat markerFmt;
    markerFmt.setMarker(marker);
    for (const QTextBlock &block : selectedBlocks(cursor)) {
        if (block.textList() == nullptr) {
            continue;
        }
        if (marker == QTextBlockFormat::MarkerType::NoMarker) {
            QTextBlockFormat fmt = block.blockFormat();
            if (fmt.hasProperty(QTextFormat::BlockMarker)) {
                fmt.clearProperty(QTextFormat::BlockMarker);
                QTextCursor(block).setBlockFormat(fmt);
            }
        } else {
            QTextCursor(block).mergeBlockFormat(markerFmt);
        }
    }
}

void StickyNote::setListOrdered(const QTextCursor &cursor, bool ordered) {
    for (const QTextBlock &block : selectedBlocks(cursor)) {
        const QTextList *textList = block.textList();
        if (!textList) {
            continue;
        }
        QTextListFormat fmt;
        fmt.setIndent(textList->format().indent());
        if (ordered) {
            richtext::hideNativeOrderedMarker(fmt, QTextListFormat::ListDecimal);
        } else {
            richtext::hideNativeListMarker(fmt);
        }
        QTextCursor(block).createList(fmt);
    }
}

void StickyNote::removeList(QTextCursor &cursor) {
    const int start = cursor.selectionStart();
    const int end = cursor.selectionEnd();
    cursor.setPosition(start);
    while (true) {
        const QTextBlock block = cursor.block();
        if (QTextList *lst = block.textList()) {
            lst->remove(block);
        }
        cursor.setBlockFormat(QTextBlockFormat());
        if (cursor.position() >= end) {
            break;
        }
        if (!cursor.movePosition(QTextCursor::NextBlock)) {
            break;
        }
    }
}

void StickyNote::finishListCommand() {
    if (!m_textEdit) {
        return;
    }
    richtext::normalizeListHierarchy(m_textEdit->document());
    m_textEdit->syncChecklistStrikethrough();
    m_textEdit->viewport()->update();
    refreshFormatBar();
}

bool StickyNote::isInteractiveWidget(QWidget *widget, const std::optional<QPoint> &gpos) const {
    if (gpos.has_value() && m_textEdit) {
        QWidget *vp = m_textEdit->viewport();
        if (widget == vp || widget == m_textEdit) {
            const QPoint vpos = vp->mapFromGlobal(*gpos);
            if (m_textEdit->markerBlockAt(vpos).has_value()) {
                return true;
            }
        }
    }
    for (const QWidget *curr = widget; curr != nullptr && curr != this;
         curr = curr->parentWidget()) {
        if (qobject_cast<const QAbstractButton *>(curr) ||
            qobject_cast<const QLineEdit *>(curr) ||
            qobject_cast<const QAbstractSlider *>(curr)) {
            return true;
        }
    }
    return false;
}

void StickyNote::setResizeCursor(Qt::CursorShape cursor) {
    if (m_currentResizeCursor.has_value() && *m_currentResizeCursor == cursor &&
        m_hasOverrideCursor) {
        return;
    }
    m_currentResizeCursor = cursor;
    setCursor(cursor);
    if (!m_hasOverrideCursor) {
        QApplication::setOverrideCursor(cursor);
        m_hasOverrideCursor = true;
    } else {
        QApplication::changeOverrideCursor(cursor);
    }
}

void StickyNote::clearResizeCursor() {
    if (m_currentResizeCursor.has_value()) {
        m_currentResizeCursor.reset();
        unsetCursor();
    }
    if (m_hasOverrideCursor) {
        while (QApplication::overrideCursor() != nullptr) {
            QApplication::restoreOverrideCursor();
        }
        m_hasOverrideCursor = false;
    }
}

StickyNote::ResizeZone StickyNote::getResizeZone(const QPoint &local) const {
    if (m_isCollapsed) {
        return ZoneNone;
    }
    constexpr int g = config::kShadowGutter;
    const int visLeft = g;
    const int visTop = g;
    const int visRight = width() - g;
    const int visBottom = height() - g;

    constexpr int outerMargin = 8;
    constexpr int innerMargin = 10;

    if (!(visLeft <= local.x() && local.x() < visRight + outerMargin &&
          visTop <= local.y() && local.y() < visBottom + outerMargin)) {
        return ZoneNone;
    }

    const bool right = local.x() > visRight - innerMargin;
    const bool bottom = local.y() > visBottom - innerMargin;
    if (bottom && right) {
        return ZoneSE;
    }
    if (bottom) {
        return ZoneS;
    }
    if (right) {
        return ZoneE;
    }
    return ZoneNone;
}

void StickyNote::lockSize(std::optional<int> widthVal, std::optional<int> heightVal) {
    const QPointer<StickyNote> self(this);
    if (m_relockTimer) {
        m_relockTimer->stop();
    }
    m_sizeUnlocked = false;
    const int w = widthVal.value_or(width());
    const int h = heightVal.value_or(height());
    setFixedSize(w, h);
    if (m_resizeHint && !m_isResizing) {
        m_resizeHint->setHovered(false);
    }
    if (isVisible()) {
        QApplication::sync();
        if (!self) {
            return;
        }
    }
    if (!m_isCollapsed && isVisible() && !isActiveWindow()) {
        scheduleBlurCollapse();
    }
}

void StickyNote::unlockSizeForResize() {
    if (!m_sizeUnlocked) {
        setMinimumSize(config::kMinNoteWidth, config::kMinNoteHeight);
        setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
        m_sizeUnlocked = true;
        if (isVisible()) {
            QApplication::sync();
        }
    }
    m_lastResizeEventTs = std::chrono::steady_clock::now();
    m_relockTimer->start();
}

QWidget *StickyNote::widgetAtGlobal(const QPoint &gpos) const {
    if (QWidget *wAt = QApplication::widgetAt(gpos); wAt && wAt->window() == this) {
        return wAt;
    }
    return childAt(mapFromGlobal(gpos));
}

bool StickyNote::tryStartResize(const QPoint &gpos) {
    QWidget *wUnder = widgetAtGlobal(gpos);
    if (isInteractiveWidget(wUnder, gpos)) {
        return false;
    }
    const ResizeZone zone = getResizeZone(mapFromGlobal(gpos));
    if (zone == ZoneNone) {
        return false;
    }
    m_isRestoring = false;
    m_geometryToRestore.clear();
    unlockSizeForResize();
    if (QWindow *wh = windowHandle(); wh && wh->startSystemResize(edgesForZone(zone))) {
        clearResizeCursor();
        return true;
    }
    m_isResizing = true;
    m_resizeZone = zone;
    m_resizeStartGlobal = gpos;
    m_resizeStartGeo = effectiveNoteRect();
    setResizeCursor(cursorForZone(zone));
    if (m_resizeHint) {
        m_resizeHint->setHovered(true);
    }
    return true;
}

void StickyNote::clearPendingDrag() {
    m_dragPending = false;
    m_dragPendingObj.clear();
}

bool StickyNote::isTitleDragTarget(QObject *obj) const {
    if (!m_titleBar) {
        return false;
    }
    if (qobject_cast<const note_widgets::DragHandle *>(obj) != nullptr || obj == m_titleBar) {
        return true;
    }
    auto *titleWidget = m_titleBar->dragHandle()->titleWidget();
    if (titleWidget->isEditing()) {
        return false;
    }
    return obj == titleWidget || obj == titleWidget->labelWidget();
}

bool StickyNote::tryStartDrag(const QPoint &gpos, QObject *obj) {
    if (!isTitleDragTarget(obj)) {
        return false;
    }
    auto *titleWidget = m_titleBar->dragHandle()->titleWidget();
    if (titleWidget->isEditing()) {
        titleWidget->commitEdit();
    }
    m_isRestoring = false;
    m_geometryToRestore.clear();
    if (m_sizeUnlocked) {
        lockSize();
    }
    if (QWindow *wh = windowHandle(); wh && wh->startSystemMove()) {
        m_systemMoveActive = true;
        m_systemMoveTimer->start();
        return true;
    }
    m_isDragging = true;
    m_dragStartGlobal = gpos;
    m_dragStartWindowPos = pos();
    return true;
}

bool StickyNote::handleMouseMove(const QPoint &gpos, Qt::MouseButtons buttons) {
    if (m_isResizing) {
        doResize(gpos);
        return true;
    }
    if (m_dragPending) {
        if (!(buttons & Qt::LeftButton)) {
            clearPendingDrag();
        } else {
            const QPoint delta = gpos - m_dragStartGlobal;
            constexpr int threshold = config::kTitleDragThresholdPx;
            if (delta.x() * delta.x() + delta.y() * delta.y() >= threshold * threshold) {
                QObject *pendingObj = m_dragPendingObj.data();
                const QPoint startGpos = m_dragStartGlobal;
                const QPoint startWinPos = m_dragStartWindowPos;
                clearPendingDrag();
                if (tryStartDrag(startGpos, pendingObj)) {
                    if (m_isDragging) {
                        m_dragStartGlobal = startGpos;
                        m_dragStartWindowPos = startWinPos;
                        move(startWinPos + delta);
                    }
                    return true;
                }
            } else {
                return true;
            }
        }
    }
    if (m_isDragging) {
        const QPoint delta = gpos - m_dragStartGlobal;
        move(m_dragStartWindowPos + delta);
        return true;
    }
    const ResizeZone zone = getResizeZone(mapFromGlobal(gpos));
    QWidget *wUnder = widgetAtGlobal(gpos);
    const bool inResizeZone = (zone != ZoneNone) && !isInteractiveWidget(wUnder, gpos);
    if (inResizeZone) {
        setResizeCursor(cursorForZone(zone));
    } else {
        clearResizeCursor();
    }
    if (m_resizeHint) {
        m_resizeHint->setHovered(inResizeZone);
    }
    return false;
}

bool StickyNote::handleMouseRelease() {
    if (m_isResizing) {
        m_isResizing = false;
        m_resizeZone = ZoneNone;
        clearResizeCursor();
        if (m_resizeHint) {
            m_resizeHint->setHovered(false);
        }
        lockSize();
        return true;
    }
    if (m_dragPending) {
        clearPendingDrag();
        return true;
    }
    if (m_isDragging) {
        m_isDragging = false;
        return true;
    }
    return false;
}

void StickyNote::doResize(const QPoint &gpos) {
    const int dx = gpos.x() - m_resizeStartGlobal.x();
    const int dy = gpos.y() - m_resizeStartGlobal.y();
    QRect geo = m_resizeStartGeo;
    if (m_resizeZone == ZoneE || m_resizeZone == ZoneSE) {
        geo.setWidth(std::max(config::kMinNoteWidth, geo.width() + dx));
    }
    if (m_resizeZone == ZoneS || m_resizeZone == ZoneSE) {
        geo.setHeight(std::max(config::kMinNoteHeight, geo.height() + dy));
    }
    setGeometry(geo);
}

}  // namespace washi
