#include "richtext.h"

#include <QFont>
#include <QHash>
#include <QList>
#include <QSet>
#include <QTextBlock>
#include <QTextBlockFormat>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTextFragment>
#include <QTextList>

#include <algorithm>
#include <array>
#include <memory>
#include <utility>

namespace washi::richtext {

namespace {

constexpr std::array<QTextListFormat::Style, 3> kListStyles = {
    QTextListFormat::ListDisc,
    QTextListFormat::ListCircle,
    QTextListFormat::ListSquare,
};

struct RomanPair {
    int value;
    const char *numeral;
};

constexpr std::array<RomanPair, 13> kRomanNumerals = {{
    {1000, "m"}, {900, "cm"}, {500, "d"}, {400, "cd"},
    {100, "c"}, {90, "xc"}, {50, "l"}, {40, "xl"},
    {10, "x"}, {9, "ix"}, {5, "v"}, {4, "iv"}, {1, "i"},
}};

QString alphaNumber(int number) {
    QString result;
    while (number > 0) {
        number -= 1;
        const int rem = number % 26;
        number /= 26;
        result.prepend(QChar('a' + rem));
    }
    return result;
}

QString romanNumber(int number) {
    if (number <= 0 || number >= 4000) {
        return QString::number(number);
    }
    QString result;
    for (const auto &pair : kRomanNumerals) {
        while (number >= pair.value) {
            result.append(QLatin1String(pair.numeral));
            number -= pair.value;
        }
    }
    return result;
}

enum class ListKindType {
    Ordered,
    Task,
    Bullet,
};

struct ListKind {
    ListKindType type = ListKindType::Bullet;
    int orderedStyleValue = 0;

    bool operator==(const ListKind &other) const noexcept = default;
};

ListKind listKindFor(const QTextBlock &block, const QTextList *textList) {
    if (const auto style = orderedListStyle(textList->format())) {
        return ListKind{ListKindType::Ordered, static_cast<int>(*style)};
    }
    if (block.blockFormat().marker() != QTextBlockFormat::MarkerType::NoMarker) {
        return ListKind{ListKindType::Task, 0};
    }
    return ListKind{ListKindType::Bullet, 0};
}

QTextListFormat canonicalListFormat(const QTextListFormat &source, int indent) {
    QTextListFormat result;
    result.setIndent(indent);
    if (const auto style = orderedListStyle(source)) {
        hideNativeOrderedMarker(result, *style);
    } else {
        hideNativeListMarker(result);
    }
    return result;
}

QTextCharFormat cleanCharFormat(const QTextCharFormat &src) {
    QTextCharFormat fmt;
    if (src.fontWeight() >= QFont::DemiBold) {
        fmt.setFontWeight(QFont::Bold);
    }
    if (src.fontItalic()) {
        fmt.setFontItalic(true);
    }
    if (src.fontUnderline() && !src.isAnchor()) {
        fmt.setFontUnderline(true);
    }
    if (src.fontStrikeOut() || src.boolProperty(kCustomStrikeProp)) {
        fmt.setProperty(kCustomStrikeProp, true);
    }
    return fmt;
}

void rebuildHtmlDocument(const QString &html, QTextDocument &dst) {
    QTextDocument src;
    src.setHtml(html);

    QTextCursor cursor(&dst);
    QHash<int, QTextList *> lists;

    QTextBlock block = src.begin();
    bool first = true;
    while (block.isValid()) {
        if (!first) {
            cursor.insertBlock(QTextBlockFormat(), QTextCharFormat());
        }
        first = false;

        QTextList *srcList = block.textList();
        QTextBlockFormat blockFmt;
        if (srcList != nullptr) {
            const auto marker = block.blockFormat().marker();
            if (marker != QTextBlockFormat::MarkerType::NoMarker) {
                blockFmt.setMarker(marker);
            }
        }
        cursor.setBlockFormat(blockFmt);

        if (srcList != nullptr) {
            const int objIdx = srcList->objectIndex();
            QTextList *dstList = lists.value(objIdx, nullptr);
            if (dstList == nullptr) {
                const QTextListFormat srcFmt = srcList->format();
                const int indent = std::max(1, srcFmt.indent());
                QTextListFormat listFmt;
                listFmt.setIndent(indent);
                if (const auto style = orderedListStyle(srcFmt)) {
                    hideNativeOrderedMarker(listFmt, *style);
                } else {
                    hideNativeListMarker(listFmt);
                }
                dstList = cursor.createList(listFmt);
                lists.insert(objIdx, dstList);
            } else {
                dstList->add(cursor.block());
            }
        }

        for (QTextBlock::iterator it = block.begin(); !it.atEnd(); ++it) {
            const QTextFragment frag = it.fragment();
            if (frag.isValid() && !frag.charFormat().isImageFormat()) {
                QString text = frag.text();
                text.remove(QChar(0xFFFC));
                text.replace(QChar(0x00A0), QLatin1Char(' '));
                if (!text.isEmpty()) {
                    cursor.insertText(text, cleanCharFormat(frag.charFormat()));
                }
            }
        }
        block = block.next();
    }

    normalizeListHierarchy(&dst);
}

}  // namespace

bool isOrderedListStyle(QTextListFormat::Style style) {
    return style == QTextListFormat::ListDecimal ||
           style == QTextListFormat::ListLowerAlpha ||
           style == QTextListFormat::ListUpperAlpha ||
           style == QTextListFormat::ListLowerRoman ||
           style == QTextListFormat::ListUpperRoman;
}

std::optional<QTextListFormat::Style> orderedListStyle(const QTextListFormat &listFormat) {
    const int stored = listFormat.intProperty(kHiddenOrderedStyleProp);
    if (stored != 0) {
        const auto s = static_cast<QTextListFormat::Style>(stored);
        return isOrderedListStyle(s) ? s : QTextListFormat::ListDecimal;
    }
    const QTextListFormat::Style style = listFormat.style();
    if (isOrderedListStyle(style)) {
        return style;
    }
    return std::nullopt;
}

bool isOrderedListFormat(const QTextListFormat &listFormat) {
    return orderedListStyle(listFormat).has_value();
}

void hideNativeListMarker(QTextListFormat &listFormat) {
    listFormat.setProperty(QTextFormat::ListStyle, kHiddenListStyleValue);
}

void hideNativeOrderedMarker(
    QTextListFormat &listFormat,
    std::optional<QTextListFormat::Style> style) {
    if (!style.has_value()) {
        style = orderedListStyle(listFormat);
    }
    if (!style.has_value()) {
        style = QTextListFormat::ListDecimal;
    }
    listFormat.setProperty(kHiddenOrderedStyleProp, static_cast<int>(*style));
    listFormat.setProperty(QTextFormat::ListStyle, kHiddenListStyleValue);
}

QString orderedMarkerText(
    QTextListFormat::Style style,
    int number,
    const QString &prefix,
    const QString &suffix) {
    QString text;
    if (style == QTextListFormat::ListLowerAlpha || style == QTextListFormat::ListUpperAlpha) {
        text = alphaNumber(number);
        if (style == QTextListFormat::ListUpperAlpha) {
            text = text.toUpper();
        }
    } else if (style == QTextListFormat::ListLowerRoman ||
               style == QTextListFormat::ListUpperRoman) {
        text = romanNumber(number);
        if (style == QTextListFormat::ListUpperRoman) {
            text = text.toUpper();
        }
    } else {
        text = QString::number(number);
    }

    const QString effectiveSuffix =
        (prefix.isEmpty() && suffix.isEmpty()) ? QStringLiteral(".") : suffix;
    return prefix + text + effectiveSuffix;
}

bool restoreOrderedListStyles(QTextDocument *doc) {
    if (!doc) {
        return false;
    }
    QSet<int> seen;
    bool changed = false;
    for (QTextBlock block = doc->begin(); block.isValid(); block = block.next()) {
        QTextList *textList = block.textList();
        if (textList && !seen.contains(textList->objectIndex())) {
            seen.insert(textList->objectIndex());
            if (const auto style = orderedListStyle(textList->format())) {
                if (textList->format().style() != *style) {
                    QTextListFormat fmt = textList->format();
                    fmt.setStyle(*style);
                    textList->setFormat(fmt);
                    changed = true;
                }
            }
        }
    }
    return changed;
}

QTextListFormat::Style styleForIndent(int indent) {
    const std::size_t idx = static_cast<std::size_t>((std::max(1, indent) - 1)) % kListStyles.size();
    return kListStyles[idx];
}

bool normalizeListHierarchy(QTextDocument *doc) {
    if (!doc) {
        return false;
    }
    struct Entry {
        QTextBlock block;
        bool hasList = false;
        QTextListFormat sourceFormat;
        int requestedLevel = 0;
        ListKind kind;
    };

    QList<Entry> entries;
    bool anyList = false;
    for (QTextBlock block = doc->begin(); block.isValid(); block = block.next()) {
        if (QTextList *tl = block.textList()) {
            anyList = true;
            const QTextListFormat srcFmt = tl->format();
            const int level = std::max(1, srcFmt.indent() + block.blockFormat().indent());
            entries.append(Entry{block, true, srcFmt, level, listKindFor(block, tl)});
        } else {
            entries.append(Entry{block, false, QTextListFormat(), 0, ListKind{}});
        }
    }
    if (!anyList) {
        return false;
    }

    bool changed = false;
    QHash<int, QPair<QTextList *, ListKind>> active;
    int previousLevel = 0;
    QTextCursor cursor(doc);
    cursor.beginEditBlock();
    for (const Entry &entry : entries) {
        if (!entry.hasList) {
            active.clear();
            previousLevel = 0;
            continue;
        }
        int level = entry.requestedLevel;
        if (previousLevel == 0) {
            level = 1;
        } else if (level > previousLevel + 1) {
            level = previousLevel + 1;
        }

        const QList<int> depths = active.keys();
        for (int depth : depths) {
            if (depth > level) {
                active.remove(depth);
            }
        }

        QTextCursor blockCursor(entry.block);
        auto it = active.constFind(level);
        if (it == active.constEnd() || it.value().second != entry.kind) {
            QTextList *targetList =
                blockCursor.createList(canonicalListFormat(entry.sourceFormat, level));
            active.insert(level, {targetList, entry.kind});
        } else {
            it.value().first->add(entry.block);
        }

        if (entry.block.blockFormat().indent() != 0) {
            QTextBlockFormat bf = entry.block.blockFormat();
            bf.clearProperty(QTextFormat::BlockIndent);
            blockCursor.setBlockFormat(bf);
            changed = true;
        }
        if (entry.sourceFormat.indent() != level) {
            changed = true;
        }
        previousLevel = level;
    }
    cursor.endEditBlock();
    return changed;
}

bool restoreStrikethroughStyles(QTextDocument *doc) {
    if (!doc) {
        return false;
    }
    bool changed = false;
    for (QTextBlock block = doc->begin(); block.isValid(); block = block.next()) {
        const bool isTaskChecked =
            block.blockFormat().marker() == QTextBlockFormat::MarkerType::Checked;
        for (QTextBlock::iterator it = block.begin(); !it.atEnd(); ++it) {
            const QTextFragment frag = it.fragment();
            if (!frag.isValid()) {
                continue;
            }
            const QTextCharFormat cf = frag.charFormat();
            if (isTaskChecked || cf.boolProperty(kCustomStrikeProp) || cf.fontStrikeOut()) {
                if (!cf.fontStrikeOut()) {
                    QTextCursor c(doc);
                    c.setPosition(frag.position());
                    c.setPosition(frag.position() + frag.length(), QTextCursor::KeepAnchor);
                    QTextCharFormat cf2;
                    cf2.setFontStrikeOut(true);
                    c.mergeCharFormat(cf2);
                    changed = true;
                }
            }
        }
    }
    return changed;
}

QString docToHtmlWithStrikethrough(const QTextDocument *doc) {
    if (!doc) {
        return {};
    }
    std::unique_ptr<QTextDocument> clone(doc->clone());
    restoreStrikethroughStyles(clone.get());
    restoreOrderedListStyles(clone.get());
    return clone->toHtml();
}

QTextDocumentFragment sanitizedFragment(const QString &html) {
    QTextDocument dst;
    rebuildHtmlDocument(html, dst);
    return QTextDocumentFragment(&dst);
}

QString sanitizedHtml(const QString &html) {
    QTextDocument dst;
    rebuildHtmlDocument(html, dst);
    return docToHtmlWithStrikethrough(&dst);
}

}  // namespace washi::richtext
