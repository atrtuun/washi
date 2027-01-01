#pragma once

#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>

#include <unordered_map>

namespace washi::config {

struct NoteTheme {
    QString id;
    QString bg;
    QString title;
    QString text;
};

struct DecoratorPreset {
    QString id;
    QString name;
    QString file;
};

struct ShadowProfile {
    int blur;
    int offsetY;
    int alpha;
};

struct ShortcutEntry {
    QString keys;
    QString description;
};

struct ShortcutSection {
    QString section;
    QList<ShortcutEntry> entries;
};

inline constexpr const char *kAppName = "washi";
inline constexpr const char *kOrgName = "washi";
inline constexpr const char *kDisplayName = "Washi";
inline constexpr const char *kDesktopFileName = "io.github.atrtuun.washi";
inline constexpr const char *kTraySymbolicIconName = "io.github.atrtuun.washi-symbolic";
inline constexpr const char *kDefaultTheme = "yellow";

inline constexpr int kTitleBarHeight = 38;
inline constexpr int kTitleBarCompactWidth = 264;
inline constexpr int kTitleBarUnfocusedHeight = 8;
inline constexpr int kShadowGutter = 20;
inline constexpr int kResizeZone = 24;
inline constexpr int kMinNoteWidth = 240;
inline constexpr int kMinNoteHeight = 160;
inline constexpr int kDefaultNoteMinWidth = 420;
inline constexpr int kDefaultNoteMinHeight = 420;
inline constexpr int kDefaultNoteMaxWidth = 720;
inline constexpr int kDefaultNoteMaxHeight = 720;
inline constexpr int kAutosaveIntervalMs = 5000;
inline constexpr int kStartupRestoreNoteLimit = 50;
inline constexpr int kNotesListCardPageSize = 100;
inline constexpr int kNotesListSearchDebounceThreshold = 100;
inline constexpr int kNotesListSearchDebounceMs = 150;

inline constexpr int kFontSize = 12;
inline constexpr int kMinNoteFontSize = 8;
inline constexpr int kMaxNoteFontSize = 24;

inline constexpr int kCollapsedCircleDiameter = 48;
inline constexpr int kCollapsedCircleGapPx = 8;
inline constexpr const char *kDefaultCollapsedCircleAnchor = "top_right";
inline constexpr int kCollapsedCircleDragThresholdPx = 5;
inline constexpr double kCollapsedCircleUnfocusedAlpha = 0.60;
inline constexpr double kCollapsedCircleUnfocusedIconAlpha = 0.90;
inline constexpr double kCollapsedCircleIdleAlpha = 0.75;
inline constexpr double kCollapsedCircleHoverAlpha = 0.88;
inline constexpr double kCollapsedCirclePressedAlpha = 0.96;
inline constexpr double kCollapsedCircleIdleScale = 0.96;
inline constexpr double kCollapsedCircleHoverScale = 1.00;
inline constexpr double kCollapsedCirclePressedScale = 0.91;
inline constexpr int kCollapsedCircleStateMs = 100;
inline constexpr int kCollapsedCirclePressMs = 65;

inline constexpr int kListIndentPx = 22;
inline constexpr int kTabStopPx = 32;
inline constexpr double kCheckedTaskTextOpacity = 0.45;

inline constexpr const char *kDefaultNoteTitle = "New Note";
inline constexpr int kMaxTitleLength = 40;
inline constexpr int kAutoSeedWordCount = 2;
inline constexpr int kTitleDragSpacerWidth = 16;
inline constexpr int kTitleDragThresholdPx = 4;

inline constexpr const char *kDefaultDecorator = "none";
inline constexpr bool kDefaultNoteDecorated = false;
inline constexpr double kDefaultDecoratorSize = 0.35;
inline constexpr double kMinDecoratorSize = 0.15;
inline constexpr double kMaxDecoratorSize = 0.80;
inline constexpr double kDefaultDecoratorOpacity = 0.85;
inline constexpr double kMinDecoratorOpacity = 0.10;
inline constexpr double kMaxDecoratorOpacity = 1.0;
inline constexpr const char *kDefaultDecoratorAnchor = "bottom_right";
inline constexpr bool kDefaultDecoratorFlipH = false;
inline constexpr bool kDefaultDecoratorFlipV = false;
inline constexpr int kDecoratorMinHeight = 40;
inline constexpr int kDecoratorMaxHeight = 400;
inline constexpr int kDecoratorEdgeMarginPx = 12;

inline constexpr int kTrayMenuNoteLimit = 10;
inline constexpr int kSaveDebounceMs = 500;
inline constexpr int kSizeRelockDelayMs = 1500;
inline constexpr int kDeleteConfirmWindowMs = 4000;

inline constexpr int kCornerRadiusPx = 8;
inline constexpr int kMenuEdgeMarginPx = 8;

inline constexpr int kNoteScrollbarWidthPx = 5;
inline constexpr int kNoteScrollbarEdgeGapPx = 1;
inline constexpr int kNoteScrollbarVerticalInsetPx = 6;
inline constexpr int kNoteScrollbarHideDelayMs = 1200;

inline constexpr ShadowProfile kShadowButtonChip{6, 2, 90};
inline constexpr ShadowProfile kShadowBodyExpanded{22, 4, 130};
inline constexpr ShadowProfile kShadowCircle{14, 3, 130};
inline constexpr ShadowProfile kShadowPanel{16, 4, 80};

inline constexpr const char *kSettingHideFromDock = "hide_from_dock";
inline constexpr const char *kSettingAutoDeleteEmpty = "auto_delete_empty";
inline constexpr bool kDefaultAutoDeleteEmpty = true;
inline constexpr const char *kSettingAutoCollapseOnBlur = "auto_collapse_on_blur";
inline constexpr bool kDefaultAutoCollapseOnBlur = true;
inline constexpr int kAutoCollapseSettleMs = 20;
inline constexpr const char *kSettingNoteFontSize = "note_font_size";
inline constexpr const char *kSettingLastSeenVersion = "last_seen_version";

inline constexpr const char *kShortcutReferenceFootnote =
    "Tab, Shift+Tab, Shift+Enter, and Ctrl+Enter apply while the cursor is inside a list.";

const QList<NoteTheme> &themes();
const NoteTheme &themeByName(const QString &name);
const QStringList &fontFamilies();
int clampNoteFontSize(int size);
int clampNoteFontSizeVariant(const QVariant &value);
const QStringList &collapsedCircleAnchors();
const QStringList &validDecoratorAnchors();
const QList<DecoratorPreset> &decoratorPresets();
const std::unordered_map<QString, QString> &shortcuts();
QString shortcut(const QString &key);
const QList<ShortcutSection> &shortcutReference();
QString normalizeDecoratorId(const QString &val);

}  // namespace washi::config
