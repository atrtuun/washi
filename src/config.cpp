#include "config.h"

#include <QVariant>
#include <algorithm>

namespace washi::config {

const QList<NoteTheme> &themes() {
    static const QList<NoteTheme> kThemes = {
        {QStringLiteral("yellow"),   QStringLiteral("#FFF176"), QStringLiteral("#F9E44A"), QStringLiteral("#1a1a1a")},
        {QStringLiteral("green"),    QStringLiteral("#B5EBBF"), QStringLiteral("#8FD9A0"), QStringLiteral("#1a1a1a")},
        {QStringLiteral("pink"),     QStringLiteral("#F9B8C6"), QStringLiteral("#F48FAA"), QStringLiteral("#1a1a1a")},
        {QStringLiteral("purple"),   QStringLiteral("#D8B8F9"), QStringLiteral("#BC8FF5"), QStringLiteral("#1a1a1a")},
        {QStringLiteral("blue"),     QStringLiteral("#B3E5FC"), QStringLiteral("#80D0F5"), QStringLiteral("#1a1a1a")},
        {QStringLiteral("gray"),     QStringLiteral("#E0E0E0"), QStringLiteral("#BDBDBD"), QStringLiteral("#1a1a1a")},
        {QStringLiteral("charcoal"), QStringLiteral("#2E3436"), QStringLiteral("#2C2C2C"), QStringLiteral("#C9CDC6")},
    };
    return kThemes;
}

const NoteTheme &themeByName(const QString &name) {
    const auto &all = themes();
    for (const auto &t : all) {
        if (t.id == name) {
            return t;
        }
    }
    return all.first();
}

const QStringList &fontFamilies() {
    static const QStringList kFamilies = {
        QStringLiteral("Noto Sans"),
        QStringLiteral("Ubuntu"),
        QStringLiteral("Segoe UI"),
        QStringLiteral("Sans Serif"),
    };
    return kFamilies;
}

int clampNoteFontSize(int size) {
    return std::max(kMinNoteFontSize, std::min(kMaxNoteFontSize, size));
}

int clampNoteFontSizeVariant(const QVariant &value) {
    bool ok = false;
    const int parsed = value.toInt(&ok);
    return clampNoteFontSize(ok ? parsed : kFontSize);
}

const QStringList &collapsedCircleAnchors() {
    static const QStringList kAnchors = {
        QStringLiteral("top_left"),
        QStringLiteral("top_right"),
        QStringLiteral("bottom_left"),
        QStringLiteral("bottom_right"),
    };
    return kAnchors;
}

const QStringList &validDecoratorAnchors() {
    static const QStringList kAnchors = {
        QStringLiteral("top_left"), QStringLiteral("top_center"), QStringLiteral("top_right"),
        QStringLiteral("middle_left"), QStringLiteral("center"), QStringLiteral("middle_right"),
        QStringLiteral("bottom_left"), QStringLiteral("bottom_center"), QStringLiteral("bottom_right"),
    };
    return kAnchors;
}

const QList<DecoratorPreset> &decoratorPresets() {
    static const QList<DecoratorPreset> kPresets = {
        {QStringLiteral("bonsai"),        QStringLiteral("Bonsai & Tea"),   QStringLiteral("sticker-bonsai.png")},
        {QStringLiteral("checklist"),     QStringLiteral("Desk Checklist"), QStringLiteral("sticker-checklist.png")},
        {QStringLiteral("folder"),        QStringLiteral("Folder & Ruler"), QStringLiteral("sticker-folder.png")},
        {QStringLiteral("sparkle_jar"),   QStringLiteral("Sparkle Jar"),    QStringLiteral("sticker-sparkle-jar.png")},
        {QStringLiteral("megaphone_cat"), QStringLiteral("Megaphone Cat"),  QStringLiteral("sticker-megaphone-cat.png")},
        {QStringLiteral("none"),          QStringLiteral("Off"),            QString()},
    };
    return kPresets;
}

const std::unordered_map<QString, QString> &shortcuts() {
    static const std::unordered_map<QString, QString> kMap = {
        {QStringLiteral("new_note"),        QStringLiteral("Ctrl+N")},
        {QStringLiteral("close_note"),      QStringLiteral("Ctrl+W")},
        {QStringLiteral("rename_note"),     QStringLiteral("F2")},
        {QStringLiteral("toggle_collapse"), QStringLiteral("Ctrl+Shift+M")},
        {QStringLiteral("find"),            QStringLiteral("Ctrl+F")},
        {QStringLiteral("paste_plain"),     QStringLiteral("Ctrl+Shift+V")},
        {QStringLiteral("bold"),            QStringLiteral("Ctrl+B")},
        {QStringLiteral("italic"),          QStringLiteral("Ctrl+I")},
        {QStringLiteral("underline"),       QStringLiteral("Ctrl+U")},
        {QStringLiteral("strike"),          QStringLiteral("Ctrl+Shift+S")},
        {QStringLiteral("bullet"),          QStringLiteral("Ctrl+Shift+L")},
        {QStringLiteral("numbered"),        QStringLiteral("Ctrl+Shift+O")},
        {QStringLiteral("checklist"),       QStringLiteral("Ctrl+Shift+K")},
    };
    return kMap;
}

QString shortcut(const QString &key) {
    const auto &map = shortcuts();
    auto it = map.find(key);
    return it != map.end() ? it->second : QString();
}

const QList<ShortcutSection> &shortcutReference() {
    static const QList<ShortcutSection> kRef = {
        {QStringLiteral("Notes"), {
            {shortcut(QStringLiteral("new_note")),        QStringLiteral("New note")},
            {shortcut(QStringLiteral("close_note")),      QStringLiteral("Close note")},
            {shortcut(QStringLiteral("rename_note")),     QStringLiteral("Rename note")},
            {shortcut(QStringLiteral("toggle_collapse")), QStringLiteral("Collapse / expand note")},
            {shortcut(QStringLiteral("find")),            QStringLiteral("Find in note")},
        }},
        {QStringLiteral("Formatting"), {
            {shortcut(QStringLiteral("bold")),        QStringLiteral("Bold")},
            {shortcut(QStringLiteral("italic")),      QStringLiteral("Italic")},
            {shortcut(QStringLiteral("underline")),   QStringLiteral("Underline")},
            {shortcut(QStringLiteral("strike")),      QStringLiteral("Strikethrough")},
            {shortcut(QStringLiteral("paste_plain")), QStringLiteral("Paste as plain text")},
        }},
        {QStringLiteral("Lists"), {
            {shortcut(QStringLiteral("bullet")),    QStringLiteral("Toggle bullet list")},
            {shortcut(QStringLiteral("numbered")),  QStringLiteral("Toggle numbered list")},
            {shortcut(QStringLiteral("checklist")), QStringLiteral("Toggle checklist")},
            {QStringLiteral("Ctrl+Enter"),          QStringLiteral("Check / uncheck task")},
            {QStringLiteral("Tab"),                 QStringLiteral("Indent to a sublist (numbering/bullet style changes each level)")},
            {QStringLiteral("Shift+Tab"),           QStringLiteral("Outdent")},
            {QStringLiteral("Shift+Enter"),         QStringLiteral("Break out of the list")},
        }},
    };
    return kRef;
}

QString normalizeDecoratorId(const QString &val) {
    if (val.isEmpty() || val == QLatin1String("0") || val == QLatin1String("false") ||
        val == QLatin1String("False") || val == QLatin1String("none") ||
        val == QLatin1String("off")) {
        return QStringLiteral("none");
    }
    if (val == QLatin1String("1") || val == QLatin1String("true") ||
        val == QLatin1String("True")) {
        return QStringLiteral("bonsai");
    }
    if (val == QLatin1String("2")) {
        return QStringLiteral("checklist");
    }
    if (val == QLatin1String("3")) {
        return QStringLiteral("folder");
    }
    if (val == QLatin1String("4")) {
        return QStringLiteral("sparkle_jar");
    }
    if (val == QLatin1String("5")) {
        return QStringLiteral("megaphone_cat");
    }
    return val;
}

}  // namespace washi::config
