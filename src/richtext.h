#pragma once

#include <QString>
#include <QTextDocument>
#include <QTextDocumentFragment>
#include <QTextFormat>
#include <QTextListFormat>

#include <optional>

namespace washi::richtext {

inline constexpr int kHiddenListStyleValue = 0;
inline constexpr QTextListFormat::Style kHiddenListStyle =
    static_cast<QTextListFormat::Style>(kHiddenListStyleValue);
inline constexpr int kHiddenOrderedStyleProp = QTextFormat::UserProperty + 4;
inline constexpr int kCustomStrikeProp = QTextFormat::UserProperty + 2;

bool isOrderedListStyle(QTextListFormat::Style style);
std::optional<QTextListFormat::Style> orderedListStyle(const QTextListFormat &listFormat);
bool isOrderedListFormat(const QTextListFormat &listFormat);

void hideNativeListMarker(QTextListFormat &listFormat);
void hideNativeOrderedMarker(
    QTextListFormat &listFormat,
    std::optional<QTextListFormat::Style> style = std::nullopt);

QString orderedMarkerText(
    QTextListFormat::Style style,
    int number,
    const QString &prefix = {},
    const QString &suffix = {});

bool restoreOrderedListStyles(QTextDocument *doc);
QTextListFormat::Style styleForIndent(int indent);
bool normalizeListHierarchy(QTextDocument *doc);
bool restoreStrikethroughStyles(QTextDocument *doc);
QString docToHtmlWithStrikethrough(const QTextDocument *doc);
QTextDocumentFragment sanitizedFragment(const QString &html);
QString sanitizedHtml(const QString &html);

}  // namespace washi::richtext
