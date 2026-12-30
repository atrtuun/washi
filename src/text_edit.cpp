#include "text_edit.h"

#include "config.h"
#include "richtext.h"
#include "widgets.h"

#include <QApplication>
#include <QBrush>
#include <QClipboard>
#include <QKeySequence>
#include <QPainter>
#include <QPalette>
#include <QPen>
#include <QPolygonF>
#include <QRegularExpression>
#include <QTextCharFormat>
#include <QTextDocument>
#include <QTextDocumentFragment>
#include <QTextLayout>
#include <QTextLine>
#include <QTextList>
#include <QTextListFormat>

#include <algorithm>
#include <cmath>
#include <memory>

namespace washi {

namespace {

constexpr auto kMarkerNone = QTextBlockFormat::MarkerType::NoMarker;
constexpr auto kMarkerUnchecked = QTextBlockFormat::MarkerType::Unchecked;
constexpr auto kMarkerChecked = QTextBlockFormat::MarkerType::Checked;

constexpr double kDiamondSizeScale = 1.2;

double markerTextGap(const QFontMetrics &metrics) {
    return static_cast<double>(metrics.horizontalAdvance(QLatin1Char(' '))) *
           kMarkerTextSpaces;
}

double glyphSizeScale(QTextListFormat::Style style) {
    if (style == QTextListFormat::ListDisc) {
        return kDiamondSizeScale * std::sqrt(2.0 / M_PI);
    }
    if (style == QTextListFormat::ListCircle) {
        return kDiamondSizeScale;
    }
    if (style == QTextListFormat::ListSquare) {
        return kDiamondSizeScale / std::sqrt(2.0);
    }
    return 1.0;
}

int trimmedRightLength(const QString &str) {
    int end = str.size();
    while (end > 0 && str.at(end - 1).isSpace()) {
        --end;
    }
    return end;
}

}  // namespace

QString stripFontSizes(const QString &html) {
    if (!html.contains(QLatin1String("font-size"), Qt::CaseInsensitive)) {
        return html;
    }
    static const QRegularExpression styleAttrRe(
        QStringLiteral(R"re(style\s*=\s*(["'])(.*?)\1)re"),
        QRegularExpression::CaseInsensitiveOption |
            QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression fontSizeDeclRe(
        QStringLiteral(R"re(\s*font-size\s*:\s*[0-9.]+\s*(?:pt|px)\s*;?)re"),
        QRegularExpression::CaseInsensitiveOption);

    QString out;
    out.reserve(html.size());
    int lastPos = 0;
    auto it = styleAttrRe.globalMatch(html);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        out.append(QStringView(html).mid(lastPos, m.capturedStart() - lastPos));
        const QString quote = m.captured(1);
        QString style = m.captured(2);
        style.remove(fontSizeDeclRe);
        out.append(QStringLiteral("style=") + quote + style + quote);
        lastPos = m.capturedEnd();
    }
    out.append(QStringView(html).mid(lastPos));
    return out;
}

bool isChecklistBlock(const QTextBlock &block) {
    if (!block.isValid() || block.textList() == nullptr) {
        return false;
    }
    return block.blockFormat().marker() != kMarkerNone;
}

bool cursorInChecklist(const QTextCursor &cursor) {
    return isChecklistBlock(cursor.block());
}

NoteTextEdit::NoteTextEdit(QWidget *parent) : QTextEdit(parent) {
    viewport()->setAutoFillBackground(false);
    document()->setIndentWidth(config::kListIndentPx);
    setTabStopDistance(config::kTabStopPx);
    connect(
        this, &QTextEdit::cursorPositionChanged, this, &NoteTextEdit::syncCursorFormatForTask);
    m_pastePlainShortcut = new QShortcut(
        QKeySequence(config::shortcut(QStringLiteral("paste_plain"))), this);
    m_pastePlainShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(m_pastePlainShortcut, &QShortcut::activated, this, &NoteTextEdit::pastePlainText);
}

bool NoteTextEdit::isStrikethrough(const QTextCursor &cursor) const {
    const QTextBlock block = cursor.block();
    if (isChecklistBlock(block) && block.blockFormat().marker() == kMarkerChecked) {
        return true;
    }
    const QTextCharFormat cf = cursor.charFormat();
    return cf.boolProperty(richtext::kCustomStrikeProp) || cf.fontStrikeOut();
}

bool NoteTextEdit::isStrikethrough(const QTextBlock &block) const {
    if (isChecklistBlock(block) && block.blockFormat().marker() == kMarkerChecked) {
        return true;
    }
    for (QTextBlock::iterator it = block.begin(); !it.atEnd(); ++it) {
        const QTextFragment frag = it.fragment();
        if (frag.isValid() &&
            (frag.charFormat().boolProperty(richtext::kCustomStrikeProp) ||
             frag.charFormat().fontStrikeOut())) {
            return true;
        }
    }
    return false;
}

bool NoteTextEdit::isStrikethrough(const QTextFragment &fragment) const {
    return fragment.charFormat().boolProperty(richtext::kCustomStrikeProp) ||
           fragment.charFormat().fontStrikeOut();
}

void NoteTextEdit::convertNativeStrikeToCustom() {
    bool changed = false;
    for (QTextBlock block = document()->begin(); block.isValid(); block = block.next()) {
        const bool isTask = isChecklistBlock(block);
        for (QTextBlock::iterator it = block.begin(); !it.atEnd(); ++it) {
            const QTextFragment frag = it.fragment();
            if (!frag.isValid()) {
                continue;
            }
            const QTextCharFormat cf = frag.charFormat();
            const bool hasNative = cf.fontStrikeOut();
            const bool hasCustom = cf.boolProperty(richtext::kCustomStrikeProp);
            if (isTask && (hasNative || hasCustom)) {
                QTextCursor c(block);
                c.setPosition(frag.position());
                c.setPosition(frag.position() + frag.length(), QTextCursor::KeepAnchor);
                QTextCharFormat cf2;
                cf2.setFontStrikeOut(false);
                cf2.setProperty(richtext::kCustomStrikeProp, false);
                c.mergeCharFormat(cf2);
                changed = true;
            } else if (!isTask && hasNative) {
                QTextCursor c(block);
                c.setPosition(frag.position());
                c.setPosition(frag.position() + frag.length(), QTextCursor::KeepAnchor);
                QTextCharFormat cf2;
                cf2.setFontStrikeOut(false);
                cf2.setProperty(richtext::kCustomStrikeProp, true);
                c.mergeCharFormat(cf2);
                changed = true;
            }
        }
    }
    if (changed) {
        viewport()->update();
    }
}

QString NoteTextEdit::toHtml() const {
    std::unique_ptr<QTextDocument> doc(document()->clone());
    richtext::normalizeListHierarchy(doc.get());
    return stripFontSizes(richtext::docToHtmlWithStrikethrough(doc.get()));
}

void NoteTextEdit::setHtml(const QString &html) {
    QTextDocument *doc = document();
    const bool wasUndo = doc->isUndoRedoEnabled();
    doc->setUndoRedoEnabled(false);
    QTextEdit::setHtml(stripFontSizes(html));
    QTextCursor editCursor(doc);
    editCursor.beginEditBlock();
    cleanLoadedBlockFormats();
    hideNativeListMarkers();
    editCursor.endEditBlock();
    doc->setUndoRedoEnabled(wasUndo);
    doc->setModified(false);
}

bool NoteTextEdit::stripDefaultPlainBlockProperties(QTextBlockFormat &fmt) {
    bool changed = false;
    auto check = [&](QTextFormat::Property key, bool isDefault) {
        if (fmt.hasProperty(key) && isDefault) {
            fmt.clearProperty(key);
            changed = true;
        }
    };
    check(QTextFormat::BlockIndent, fmt.indent() == 0);
    check(QTextFormat::TextIndent, fmt.textIndent() == 0.0);
    check(QTextFormat::LayoutDirection, fmt.layoutDirection() == Qt::LeftToRight);
    check(QTextFormat::BlockMarker, fmt.marker() == kMarkerNone);
    check(QTextFormat::BlockTopMargin, fmt.topMargin() == 0.0);
    check(QTextFormat::BlockBottomMargin, fmt.bottomMargin() == 0.0);
    check(QTextFormat::BlockLeftMargin, fmt.leftMargin() == 0.0);
    check(QTextFormat::BlockRightMargin, fmt.rightMargin() == 0.0);
    return changed;
}

void NoteTextEdit::cleanLoadedBlockFormats() {
    for (QTextBlock block = document()->begin(); block.isValid(); block = block.next()) {
        if (block.textList() == nullptr) {
            QTextBlockFormat fmt = block.blockFormat();
            if (!fmt.properties().isEmpty() && stripDefaultPlainBlockProperties(fmt)) {
                QTextCursor(block).setBlockFormat(fmt);
            }
        }
    }
}

bool NoteTextEdit::selectionNeedsCustomHtmlExport() const {
    const QTextCursor cursor = textCursor();
    const int start = cursor.selectionStart();
    const int end = cursor.selectionEnd();
    if (start >= end) {
        return false;
    }
    for (QTextBlock block = document()->findBlock(start);
         block.isValid() && block.position() < end;
         block = block.next()) {
        if (QTextList *tl = block.textList()) {
            if (richtext::orderedListStyle(tl->format()).has_value()) {
                return true;
            }
            if (block.blockFormat().marker() == kMarkerChecked) {
                return true;
            }
        }
        for (QTextBlock::iterator it = block.begin(); !it.atEnd(); ++it) {
            const QTextFragment frag = it.fragment();
            if (!frag.isValid()) {
                continue;
            }
            const int fragStart = frag.position();
            const int fragEnd = fragStart + frag.length();
            if (fragEnd > start && fragStart < end &&
                frag.charFormat().boolProperty(richtext::kCustomStrikeProp)) {
                return true;
            }
        }
    }
    return false;
}

QMimeData *NoteTextEdit::createMimeDataFromSelection() const {
    QMimeData *data = QTextEdit::createMimeDataFromSelection();
    if (!selectionNeedsCustomHtmlExport()) {
        return data;
    }
    std::unique_ptr<QTextDocument> clone(document()->clone());
    richtext::restoreOrderedListStyles(clone.get());
    richtext::restoreStrikethroughStyles(clone.get());
    const QTextCursor cursor = textCursor();
    QTextCursor cloneCursor(clone.get());
    cloneCursor.setPosition(cursor.selectionStart());
    cloneCursor.setPosition(cursor.selectionEnd(), QTextCursor::KeepAnchor);

    auto *fixed = new QMimeData();
    const QStringList formats = data->formats();
    for (const QString &fmt : formats) {
        if (fmt == QLatin1String("text/html")) {
            QString html = QTextDocumentFragment(cloneCursor).toHtml();
            html.remove(QStringLiteral("<!--StartFragment-->"));
            html.remove(QStringLiteral("<!--EndFragment-->"));
            fixed->setHtml(html);
        } else {
            fixed->setData(fmt, data->data(fmt));
        }
    }
    delete data;
    return fixed;
}

void NoteTextEdit::syncCursorFormatForTask() {
    const QTextCursor cursor = textCursor();
    const QTextBlock block = cursor.block();
    const bool inChecklist = isChecklistBlock(block);
    const bool isChecked = inChecklist && block.blockFormat().marker() == kMarkerChecked;

    QTextCharFormat cf = currentCharFormat();
    bool changed = false;

    if (inChecklist &&
        (cf.fontStrikeOut() || cf.boolProperty(richtext::kCustomStrikeProp))) {
        cf.setFontStrikeOut(false);
        cf.setProperty(richtext::kCustomStrikeProp, false);
        changed = true;
    }

    const bool hasFade = cf.boolProperty(kCheckedFadeProp);
    if (isChecked) {
        const QColor fadeColor = checkedTaskTextColor();
        if (!hasFade || cf.foreground().style() == Qt::NoBrush ||
            cf.foreground().color() != fadeColor) {
            cf.setForeground(QBrush(fadeColor));
            cf.setProperty(kCheckedFadeProp, true);
            changed = true;
        }
    } else if (hasFade) {
        cf.setForeground(QBrush());
        cf.setProperty(kCheckedFadeProp, false);
        changed = true;
    }

    if (changed) {
        setCurrentCharFormat(cf);
    }
}

QColor NoteTextEdit::checkedTaskTextColor() const {
    QColor base = m_listMarkerColor.value_or(palette().color(QPalette::Text));
    base.setAlphaF(config::kCheckedTaskTextOpacity);
    return base;
}

void NoteTextEdit::mergeFragmentColor(
    const QTextBlock &block,
    const QTextFragment &frag,
    const QColor *color,
    bool fade) {
    QTextCursor cursor(block);
    cursor.setPosition(frag.position());
    cursor.setPosition(frag.position() + frag.length(), QTextCursor::KeepAnchor);
    QTextCharFormat fmt;
    fmt.setForeground(color ? QBrush(*color) : QBrush());
    fmt.setProperty(kCheckedFadeProp, fade);
    cursor.mergeCharFormat(fmt);
}

bool NoteTextEdit::setBlockCheckedFade(const QTextBlock &block, const QColor &fadeColor) {
    if (!block.isValid()) {
        return false;
    }
    const bool shouldFade =
        isChecklistBlock(block) && block.blockFormat().marker() == kMarkerChecked;
    bool changed = false;
    for (QTextBlock::iterator it = block.begin(); !it.atEnd(); ++it) {
        const QTextFragment frag = it.fragment();
        if (!frag.isValid()) {
            continue;
        }
        const QTextCharFormat cf = frag.charFormat();
        const bool hasFade = cf.boolProperty(kCheckedFadeProp);
        if (shouldFade) {
            if (!hasFade || cf.foreground().style() == Qt::NoBrush ||
                cf.foreground().color() != fadeColor) {
                mergeFragmentColor(block, frag, &fadeColor, true);
                changed = true;
            }
        } else if (hasFade) {
            mergeFragmentColor(block, frag, nullptr, false);
            changed = true;
        }
    }
    return changed;
}

bool NoteTextEdit::refreshCheckedTaskFade() {
    const QColor fadeColor = checkedTaskTextColor();
    bool changed = false;
    for (QTextBlock block = document()->begin(); block.isValid(); block = block.next()) {
        if (setBlockCheckedFade(block, fadeColor)) {
            changed = true;
        }
    }
    if (changed) {
        viewport()->update();
    }
    return changed;
}

void NoteTextEdit::syncChecklistStrikethrough() {
    convertNativeStrikeToCustom();
    refreshCheckedTaskFade();
    viewport()->update();
}

void NoteTextEdit::setListMarkerColor(const QString &color, const QString &background) {
    m_listMarkerColor = QColor(color);
    if (!background.isEmpty()) {
        m_noteBackgroundColor = QColor(background);
    } else {
        m_noteBackgroundColor.reset();
    }
    refreshCheckedTaskFade();
    viewport()->update();
}

void NoteTextEdit::hideNativeListMarkers() {
    QSet<int> seen;
    for (QTextBlock block = document()->begin(); block.isValid(); block = block.next()) {
        QTextList *tl = block.textList();
        if (tl && !seen.contains(tl->objectIndex())) {
            seen.insert(tl->objectIndex());
            QTextListFormat fmt = tl->format();
            if (const auto style = richtext::orderedListStyle(fmt)) {
                richtext::hideNativeOrderedMarker(fmt, *style);
            } else {
                richtext::hideNativeListMarker(fmt);
            }
            tl->setFormat(fmt);
        }
    }
    convertNativeStrikeToCustom();
    refreshCheckedTaskFade();
}

bool NoteTextEdit::clearOrphanedListFormat(const QList<QTextBlock> &blocks) {
    bool changed = false;
    for (const QTextBlock &block : blocks) {
        if (!block.isValid() || block.textList() != nullptr) {
            continue;
        }
        const QTextBlockFormat fmt = block.blockFormat();
        if (fmt.indent() != 0 || fmt.marker() != kMarkerNone) {
            QTextCursor(block).setBlockFormat(QTextBlockFormat());
            changed = true;
        }
    }
    if (changed) {
        refreshCheckedTaskFade();
        viewport()->update();
        emit markerToggled();
    }
    return changed;
}

void NoteTextEdit::clearOrphanedListFormatAfterEdit() {
    QTextCursor cursor = textCursor();
    const QTextBlock block = cursor.block();
    if (!block.isValid() || block.textList() != nullptr) {
        return;
    }
    const QTextBlockFormat fmt = block.blockFormat();
    if (fmt.indent() == 0 && fmt.marker() == kMarkerNone) {
        return;
    }
    cursor.joinPreviousEditBlock();
    cursor.setBlockFormat(QTextBlockFormat());
    cursor.endEditBlock();
    refreshCheckedTaskFade();
    viewport()->update();
    emit markerToggled();
}

QFont NoteTextEdit::markerFont(const QTextBlock &block) const {
    QFont font(block.charFormat().font());
    font.setWeight(QFont::Normal);
    font.setStyle(QFont::StyleNormal);
    font.setItalic(false);
    font.setUnderline(false);
    font.setStrikeOut(false);
    font.setOverline(false);
    return font;
}

std::optional<QRectF> NoteTextEdit::checkboxRectForBlock(const QTextBlock &block) const {
    if (!isChecklistBlock(block)) {
        return std::nullopt;
    }
    const QTextLayout *layout = block.layout();
    if (!layout || layout->lineCount() == 0) {
        return std::nullopt;
    }
    const QTextLine line = layout->lineAt(0);
    const QRect cr = cursorRect(QTextCursor(block));
    const double centerY = cr.top() + line.naturalTextRect().center().y();
    const QFontMetrics metrics(markerFont(block));
    const double glyphSize = std::max(2.0, static_cast<double>(metrics.lineSpacing()) / 3.0);
    const double boxSize = glyphSize * 1.5;
    const double spaceBehind = markerTextGap(metrics);
    const double centerX = cr.left() - spaceBehind - boxSize / 2.0;
    return QRectF(centerX - boxSize / 2.0, centerY - boxSize / 2.0, boxSize, boxSize);
}

double NoteTextEdit::bulletSizeForFont(const QFont &font) {
    const QFontMetrics metrics(font);
    return std::max(2.0, static_cast<double>(metrics.lineSpacing()) / 4.0);
}

std::pair<double, double> NoteTextEdit::bulletGlyphGeometry(
    double textLeft, double textGap, double baseSize, int indent) {
    const QTextListFormat::Style style = richtext::styleForIndent(indent);
    const double size = baseSize * glyphSizeScale(style);
    const double rightEdge = textLeft - textGap;
    return {rightEdge - size / 2.0, size};
}

std::optional<std::tuple<QPointF, QString, QFont>> NoteTextEdit::orderedMarkerAnchor(
    const QTextBlock &block) const {
    const QTextList *tl = block.textList();
    if (!tl) {
        return std::nullopt;
    }
    const QTextListFormat listFormat = tl->format();
    const auto style = richtext::orderedListStyle(listFormat);
    if (!style.has_value()) {
        return std::nullopt;
    }
    const QTextLayout *layout = block.layout();
    if (!layout || layout->lineCount() == 0) {
        return std::nullopt;
    }
    const QTextLine line = layout->lineAt(0);
    const QFont font = markerFont(block);
    const QFontMetrics metrics(font);
    const QString label = richtext::orderedMarkerText(
        *style,
        tl->itemNumber(block) + 1,
        listFormat.numberPrefix(),
        listFormat.numberSuffix());
    const QRect cr = cursorRect(QTextCursor(block));
    const double right = cr.left() - markerTextGap(metrics);
    const double baseline = cr.top() + line.y() + line.ascent();
    return std::make_tuple(
        QPointF(right - metrics.horizontalAdvance(label), baseline), label, font);
}

void NoteTextEdit::paintEvent(QPaintEvent *event) {
    QTextEdit::paintEvent(event);

    QPainter painter(viewport());
    painter.setRenderHint(QPainter::Antialiasing);
    const QColor defaultColor = m_listMarkerColor.value_or(palette().color(QPalette::Text));
    const QColor checkedColor = checkedTaskTextColor();
    painter.setPen(defaultColor);

    const QRect vp = viewport()->rect();
    QTextBlock block = cursorForPosition(QPoint(0, std::max(0, vp.top()))).block();
    if (!block.isValid()) {
        block = document()->begin();
    }

    while (block.isValid()) {
        const QTextLayout *layout = block.layout();
        if (layout && layout->lineCount() > 0) {
            const QRect cr = cursorRect(QTextCursor(block));
            const QTextList *tl = block.textList();
            const QTextLine line0 = layout->lineAt(0);
            int line0StartPos = line0.textStart();
            const double line0StartX = line0.cursorToX(&line0StartPos);
            const double baseX = cr.left() - line0StartX;

            if (tl != nullptr) {
                const QRectF lineRect = line0.naturalTextRect();
                const double centerY = cr.top() + lineRect.center().y();
                if (vp.top() - 12 <= centerY && centerY <= vp.bottom() + 12) {
                    const QFont font = markerFont(block);
                    const QFontMetrics metrics(font);
                    const auto marker = block.blockFormat().marker();
                    painter.setPen(defaultColor);
                    if (marker != kMarkerNone) {
                        if (const auto rect = checkboxRectForBlock(block)) {
                            paintCheckMarker(painter, *rect, marker, defaultColor);
                        }
                    } else if (richtext::orderedListStyle(tl->format()).has_value()) {
                        if (const auto anchor = orderedMarkerAnchor(block)) {
                            const auto &[position, label, labelFont] = *anchor;
                            painter.save();
                            painter.setFont(labelFont);
                            painter.drawText(position, label);
                            painter.restore();
                        }
                    } else {
                        const int indent = tl->format().indent();
                        const auto [centerX, bulletSize] = bulletGlyphGeometry(
                            cr.left(),
                            markerTextGap(metrics),
                            bulletSizeForFont(font),
                            indent);
                        paintListGlyph(painter, centerX, centerY, bulletSize, indent);
                    }
                }
            }

            const bool isCheckedTask =
                (tl != nullptr && block.blockFormat().marker() == kMarkerChecked);
            struct StruckSpan {
                int start;
                int end;
                QColor color;
            };
            QList<StruckSpan> struckSpans;
            if (!isCheckedTask) {
                for (QTextBlock::iterator it = block.begin(); !it.atEnd(); ++it) {
                    const QTextFragment frag = it.fragment();
                    if (!frag.isValid()) {
                        continue;
                    }
                    const QTextCharFormat cf = frag.charFormat();
                    if (cf.boolProperty(richtext::kCustomStrikeProp) || cf.fontStrikeOut()) {
                        const int s = frag.position() - block.position();
                        const int e = s + frag.length();
                        const QColor col = (cf.foreground().style() != Qt::NoBrush)
                                               ? cf.foreground().color()
                                               : defaultColor;
                        struckSpans.append(StruckSpan{s, e, col});
                    }
                }
            }

            if (isCheckedTask || !struckSpans.isEmpty()) {
                const QString blockText = block.text();
                for (int i = 0; i < layout->lineCount(); ++i) {
                    const QTextLine line = layout->lineAt(i);
                    const double centerY = cr.top() + line.naturalTextRect().center().y();
                    if (centerY < vp.top() - 12 || centerY > vp.bottom() + 12) {
                        continue;
                    }
                    const int drawY = static_cast<int>(std::llround(centerY));
                    const int lStart = line.textStart();
                    const int lLen = line.textLength();
                    const int lEnd = lStart + lLen;
                    if (isCheckedTask) {
                        const int txtLen = trimmedRightLength(blockText.mid(lStart, lLen));
                        if (txtLen > 0) {
                            int p1 = lStart;
                            int p2 = lStart + txtLen;
                            const double x1 = line.cursorToX(&p1);
                            const double x2 = line.cursorToX(&p2);
                            if (x2 > x1) {
                                painter.setPen(QPen(checkedColor, 1.0));
                                painter.drawLine(
                                    static_cast<int>(baseX + x1),
                                    drawY,
                                    static_cast<int>(baseX + x2),
                                    drawY);
                            }
                        }
                    } else {
                        for (const auto &span : struckSpans) {
                            const int ovStart = std::max(span.start, lStart);
                            int ovEnd = std::min(span.end, lEnd);
                            if (ovStart < ovEnd) {
                                if (ovEnd == lEnd) {
                                    ovEnd = ovStart +
                                            trimmedRightLength(blockText.mid(ovStart, ovEnd - ovStart));
                                }
                                if (ovStart < ovEnd) {
                                    int p1 = ovStart;
                                    int p2 = ovEnd;
                                    const double x1 = line.cursorToX(&p1);
                                    const double x2 = line.cursorToX(&p2);
                                    if (x2 > x1) {
                                        painter.setPen(QPen(span.color, 1.0));
                                        painter.drawLine(
                                            static_cast<int>(baseX + x1),
                                            drawY,
                                            static_cast<int>(baseX + x2),
                                            drawY);
                                    }
                                }
                            }
                        }
                    }
                }
            }

            const QTextLine lastLine = layout->lineAt(layout->lineCount() - 1);
            const double lastY = cr.top() + lastLine.naturalTextRect().bottom();
            if (lastY > vp.bottom() + 12) {
                break;
            }
        }
        block = block.next();
    }
}

void NoteTextEdit::paintListGlyph(
    QPainter &painter, double centerX, double centerY, double size, int indent) {
    const QRectF rect(centerX - size / 2.0, centerY - size / 2.0, size, size);
    const QTextListFormat::Style style = richtext::styleForIndent(indent);
    if (style == QTextListFormat::ListDisc) {
        painter.save();
        painter.setBrush(painter.pen().color());
        painter.setPen(Qt::NoPen);
        painter.drawEllipse(rect);
        painter.restore();
    } else if (style == QTextListFormat::ListCircle) {
        const double half = size / 2.0;
        const QPolygonF diamond({
            QPointF(centerX, centerY - half),
            QPointF(centerX + half, centerY),
            QPointF(centerX, centerY + half),
            QPointF(centerX - half, centerY),
        });
        painter.save();
        painter.setBrush(painter.pen().color());
        painter.setPen(Qt::NoPen);
        painter.drawPolygon(diamond);
        painter.restore();
    } else {
        painter.fillRect(rect, painter.pen().brush());
    }
}

void NoteTextEdit::paintCheckMarker(
    QPainter &painter,
    const QRectF &rect,
    QTextBlockFormat::MarkerType marker,
    const QColor &inkColor) {
    const QColor ink = inkColor.isValid() ? inkColor : painter.pen().color();
    const double boxSize = rect.width();
    painter.save();
    if (marker == kMarkerChecked) {
        painter.setBrush(ink);
        painter.setPen(QPen(ink, std::max(1.0, painter.pen().widthF())));
    } else {
        painter.setBrush(Qt::NoBrush);
    }
    painter.drawRoundedRect(rect, 1.5, 1.5);
    if (marker == kMarkerChecked) {
        QColor tickColor;
        if (m_noteBackgroundColor.has_value()) {
            tickColor = *m_noteBackgroundColor;
        } else if (ink.lightness() > 160) {
            tickColor = QColor(QStringLiteral("#1a1a1a"));
        } else {
            tickColor = QColor(QStringLiteral("#ffffff"));
        }
        QPen pen(tickColor);
        pen.setWidthF(std::max(1.6, boxSize * 0.14));
        pen.setCapStyle(Qt::RoundCap);
        pen.setJoinStyle(Qt::RoundJoin);
        painter.setPen(pen);
        painter.drawPolyline(QPolygonF({
            QPointF(rect.left() + boxSize * 0.22, rect.top() + boxSize * 0.52),
            QPointF(rect.left() + boxSize * 0.44, rect.top() + boxSize * 0.74),
            QPointF(rect.left() + boxSize * 0.80, rect.top() + boxSize * 0.26),
        }));
    }
    painter.restore();
}

void NoteTextEdit::resetNewListItemFormat(QTextCursor &cursor) {
    QTextCharFormat fmt;
    fmt.setFontWeight(QFont::Normal);
    fmt.setFontItalic(false);
    fmt.setFontUnderline(false);
    fmt.setFontStrikeOut(false);
    fmt.setProperty(richtext::kCustomStrikeProp, false);
    fmt.setForeground(QBrush());
    fmt.setBackground(QBrush());
    fmt.setProperty(kCheckedFadeProp, false);
    cursor.setBlockCharFormat(fmt);
    cursor.setCharFormat(fmt);
    setCurrentCharFormat(fmt);
}

void NoteTextEdit::keyPressEvent(QKeyEvent *event) {
    const int key = event->key();
    const Qt::KeyboardModifiers mods = event->modifiers();
    const Qt::KeyboardModifiers cleanMods = mods & ~Qt::KeypadModifier;
    QTextCursor cursor = textCursor();

    if (key == Qt::Key_V && cleanMods == (Qt::ControlModifier | Qt::ShiftModifier)) {
        pastePlainText();
        return;
    }

    if (key == Qt::Key_Backspace && mods == Qt::NoModifier && !cursor.hasSelection() &&
        cursor.positionInBlock() == 0 && cursor.currentList() != nullptr) {
        backspaceListItem(cursor);
        return;
    }

    if ((key == Qt::Key_Tab || key == Qt::Key_Backtab) && cursor.currentList() != nullptr) {
        const bool increase = (key == Qt::Key_Tab) && !(mods & Qt::ShiftModifier);
        changeListIndent(increase);
        return;
    }

    if ((key == Qt::Key_Return || key == Qt::Key_Enter) &&
        cleanMods == Qt::ControlModifier) {
        toggleCurrentChecklistItems();
        return;
    }

    if ((key == Qt::Key_Return || key == Qt::Key_Enter) &&
        cleanMods == Qt::ShiftModifier && cursor.currentList() != nullptr) {
        breakOutOfList();
        return;
    }

    if ((key == Qt::Key_Return || key == Qt::Key_Enter) &&
        cleanMods == Qt::NoModifier && cursor.currentList() != nullptr) {
        if (!cursor.hasSelection() && cursor.block().length() == 1 &&
            cursor.currentList()->format().indent() > 1) {
            changeListIndent(false);
            emit markerToggled();
            return;
        }

        const bool inChecklist = isChecklistBlock(cursor.block());
        QTextEdit::keyPressEvent(event);
        QTextCursor newCursor = textCursor();
        const QTextBlock newBlock = newCursor.block();
        const bool resetItem =
            (newBlock.textList() != nullptr && newBlock.text().isEmpty());
        if (inChecklist || resetItem) {
            newCursor.joinPreviousEditBlock();
            if (inChecklist) {
                QTextBlockFormat fmt = newCursor.blockFormat();
                if (fmt.marker() == kMarkerChecked) {
                    fmt.setMarker(kMarkerUnchecked);
                    newCursor.setBlockFormat(fmt);
                }
                QTextCharFormat cf = newCursor.charFormat();
                if (cf.fontStrikeOut() || cf.boolProperty(richtext::kCustomStrikeProp)) {
                    cf.setFontStrikeOut(false);
                    cf.setProperty(richtext::kCustomStrikeProp, false);
                    newCursor.setCharFormat(cf);
                    setCurrentCharFormat(cf);
                }
            }
            if (resetItem) {
                resetNewListItemFormat(newCursor);
            }
            newCursor.endEditBlock();
        }
        clearOrphanedListFormatAfterEdit();
        return;
    }

    if (event->text() == QLatin1String(" ") && !cursor.hasSelection() &&
        !(mods & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) &&
        tryMarkdownListTrigger(cursor)) {
        return;
    }

    if ((key == Qt::Key_Return || key == Qt::Key_Enter) &&
        cleanMods == Qt::NoModifier && cursor.currentList() == nullptr &&
        !cursor.hasSelection() && cursor.block().length() == 1 &&
        cursor.blockFormat() != QTextBlockFormat()) {
        cursor.insertBlock(QTextBlockFormat(), currentCharFormat());
        setTextCursor(cursor);
        ensureCursorVisible();
        return;
    }

    QTextEdit::keyPressEvent(event);
    clearOrphanedListFormatAfterEdit();
}

bool NoteTextEdit::tryMarkdownListTrigger(QTextCursor &cursor) {
    const QTextBlock block = cursor.block();
    const QString prefix = block.text().left(cursor.positionInBlock());
    QTextList *currentList = cursor.currentList();

    if (currentList == nullptr) {
        enum class Kind { Ordered, Bullet, Checklist } kind;
        std::optional<QTextBlockFormat::MarkerType> marker;
        if (prefix == QLatin1String("1.") || prefix == QLatin1String("1)")) {
            kind = Kind::Ordered;
        } else if (prefix == QLatin1String("-") || prefix == QLatin1String("*")) {
            kind = Kind::Bullet;
        } else if (prefix == QLatin1String("[]") || prefix == QLatin1String("[ ]")) {
            kind = Kind::Checklist;
            marker = kMarkerUnchecked;
        } else if (prefix == QLatin1String("[x]") || prefix == QLatin1String("[X]")) {
            kind = Kind::Checklist;
            marker = kMarkerChecked;
        } else {
            return false;
        }

        cursor.beginEditBlock();
        cursor.setPosition(block.position(), QTextCursor::KeepAnchor);
        cursor.removeSelectedText();
        QTextListFormat listFmt;
        listFmt.setIndent(1);
        if (kind == Kind::Ordered) {
            richtext::hideNativeOrderedMarker(listFmt, QTextListFormat::ListDecimal);
        } else {
            richtext::hideNativeListMarker(listFmt);
        }
        cursor.createList(listFmt);
        if (marker.has_value()) {
            QTextBlockFormat bf = cursor.blockFormat();
            bf.setMarker(*marker);
            cursor.setBlockFormat(bf);
            if (*marker == kMarkerChecked) {
                setBlockCheckedFade(cursor.block(), checkedTaskTextColor());
            }
        }
        cursor.endEditBlock();
        setTextCursor(cursor);
        syncCursorFormatForTask();
        viewport()->update();
        emit markerToggled();
        return true;
    }

    if (!richtext::orderedListStyle(currentList->format()).has_value() &&
        !isChecklistBlock(block) &&
        (prefix == QLatin1String("[]") || prefix == QLatin1String("[ ]") ||
         prefix == QLatin1String("[x]") || prefix == QLatin1String("[X]"))) {
        const auto marker =
            (prefix == QLatin1String("[x]") || prefix == QLatin1String("[X]"))
                ? kMarkerChecked
                : kMarkerUnchecked;
        cursor.beginEditBlock();
        cursor.setPosition(block.position(), QTextCursor::KeepAnchor);
        cursor.removeSelectedText();
        QTextBlockFormat markerFmt;
        markerFmt.setMarker(marker);
        cursor.mergeBlockFormat(markerFmt);
        richtext::normalizeListHierarchy(document());
        if (marker == kMarkerChecked) {
            setBlockCheckedFade(cursor.block(), checkedTaskTextColor());
        }
        cursor.endEditBlock();
        setTextCursor(cursor);
        syncCursorFormatForTask();
        viewport()->update();
        emit markerToggled();
        return true;
    }
    return false;
}

bool NoteTextEdit::canPastePlainText() const {
    if (isReadOnly()) {
        return false;
    }
    const QClipboard *clipboard = QApplication::clipboard();
    if (!clipboard) {
        return false;
    }
    const QMimeData *mime = clipboard->mimeData();
    return mime != nullptr && mime->hasText() && !mime->text().isEmpty();
}

bool NoteTextEdit::pastePlainText() {
    if (isReadOnly()) {
        return false;
    }
    const QClipboard *clipboard = QApplication::clipboard();
    if (!clipboard) {
        return false;
    }
    const QMimeData *mime = clipboard->mimeData();
    if (!mime || !mime->hasText() || mime->text().isEmpty()) {
        return false;
    }
    QMimeData plain;
    plain.setText(mime->text());
    insertFromMimeData(&plain);
    return true;
}

void NoteTextEdit::insertFromMimeData(const QMimeData *source) {
    if (!source) {
        return;
    }
    if (source->hasHtml()) {
        textCursor().insertFragment(richtext::sanitizedFragment(source->html()));
        ensureCursorVisible();
    } else {
        QTextEdit::insertFromMimeData(source);
    }
    hideNativeListMarkers();
}

std::optional<QTextBlock> NoteTextEdit::markerBlockAt(const QPoint &pos) const {
    const QPointF pf(pos);
    for (QTextBlock block = document()->begin(); block.isValid(); block = block.next()) {
        if (isChecklistBlock(block)) {
            if (const auto rect = checkboxRectForBlock(block)) {
                if (rect->adjusted(-3.0, -2.0, 3.0, 2.0).contains(pf)) {
                    return block;
                }
            }
        }
    }
    return std::nullopt;
}

void NoteTextEdit::contextMenuEvent(QContextMenuEvent *event) {
    const QPoint p = event->pos();
    widgets::WashiMenu *menu = widgets::buildStandardTextMenu(this, &p);
    menu->exec(event->globalPos());
    menu->deleteLater();
}

void NoteTextEdit::mousePressEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton) {
        if (const auto block = markerBlockAt(event->pos())) {
            m_pressedMarker = true;
            toggleMarker(*block);
            event->accept();
            return;
        }
    }
    m_pressedMarker = false;
    QTextEdit::mousePressEvent(event);
}

void NoteTextEdit::mouseDoubleClickEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton && markerBlockAt(event->pos()).has_value()) {
        mousePressEvent(event);
        return;
    }
    QTextEdit::mouseDoubleClickEvent(event);
}

void NoteTextEdit::mouseReleaseEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton) {
        if (m_pressedMarker) {
            m_pressedMarker = false;
            event->accept();
            return;
        }
        const Qt::TextInteractionFlags flags = textInteractionFlags();
        if (flags & Qt::TextEditable) {
            setTextInteractionFlags(flags & ~Qt::TextEditable);
            QTextEdit::mouseReleaseEvent(event);
            setTextInteractionFlags(flags);
            return;
        }
    }
    QTextEdit::mouseReleaseEvent(event);
}

void NoteTextEdit::mouseMoveEvent(QMouseEvent *event) {
    QTextEdit::mouseMoveEvent(event);
    const QPoint pos = event->pos();
    if (markerBlockAt(pos).has_value()) {
        viewport()->setCursor(Qt::PointingHandCursor);
    } else if (isChecklistBlock(cursorForPosition(pos).block())) {
        viewport()->setCursor(Qt::IBeamCursor);
    }
}

void NoteTextEdit::applyMarkerState(
    const QTextBlock &block, QTextBlockFormat::MarkerType newMarker) {
    QTextCursor cursor(block);
    QTextBlockFormat markerFmt;
    markerFmt.setMarker(newMarker);
    cursor.mergeBlockFormat(markerFmt);

    cursor.select(QTextCursor::BlockUnderCursor);
    QTextCharFormat charFmt;
    charFmt.setFontStrikeOut(false);
    charFmt.setProperty(richtext::kCustomStrikeProp, false);
    if (newMarker == kMarkerChecked) {
        charFmt.setForeground(QBrush(checkedTaskTextColor()));
        charFmt.setProperty(kCheckedFadeProp, true);
    } else {
        charFmt.setForeground(QBrush());
        charFmt.setProperty(kCheckedFadeProp, false);
    }
    cursor.mergeCharFormat(charFmt);
}

void NoteTextEdit::toggleMarker(const QTextBlock &block) {
    const bool isChecked = (block.blockFormat().marker() == kMarkerChecked);
    const auto newMarker = isChecked ? kMarkerUnchecked : kMarkerChecked;

    m_syncingStrike = true;
    QTextCursor editCursor(block);
    editCursor.beginEditBlock();
    applyMarkerState(block, newMarker);
    editCursor.endEditBlock();
    m_syncingStrike = false;

    syncCursorFormatForTask();
    viewport()->update();
    emit markerToggled();
}

bool NoteTextEdit::toggleCurrentChecklistItems() {
    const QTextCursor cursor = textCursor();
    QList<QTextBlock> blocks;
    if (cursor.hasSelection()) {
        const int start = cursor.selectionStart();
        const int end = cursor.selectionEnd();
        const QTextBlock first = document()->findBlock(start);
        const QTextBlock last = document()->findBlock(std::max(start, end - 1));
        for (QTextBlock b = first; b.isValid(); b = b.next()) {
            if (isChecklistBlock(b)) {
                blocks.append(b);
            }
            if (b == last) {
                break;
            }
        }
    } else {
        const QTextBlock b = cursor.block();
        if (isChecklistBlock(b)) {
            blocks.append(b);
        }
    }

    if (blocks.isEmpty()) {
        return false;
    }

    bool allChecked = true;
    for (const QTextBlock &b : blocks) {
        if (b.blockFormat().marker() != kMarkerChecked) {
            allChecked = false;
            break;
        }
    }
    const auto newMarker = allChecked ? kMarkerUnchecked : kMarkerChecked;

    m_syncingStrike = true;
    QTextCursor editCursor(blocks.first());
    editCursor.beginEditBlock();
    for (const QTextBlock &b : blocks) {
        applyMarkerState(b, newMarker);
    }
    editCursor.endEditBlock();
    m_syncingStrike = false;

    syncCursorFormatForTask();
    viewport()->update();
    emit markerToggled();
    return true;
}

void NoteTextEdit::backspaceListItem(QTextCursor &cursor) {
    QTextList *tl = cursor.currentList();
    if (!tl) {
        return;
    }
    if (tl->format().indent() > 1) {
        changeListIndent(false);
    } else {
        cursor.beginEditBlock();
        tl->remove(cursor.block());
        cursor.setBlockFormat(QTextBlockFormat());
        cursor.endEditBlock();
        refreshCheckedTaskFade();
        setTextCursor(cursor);
        syncCursorFormatForTask();
        viewport()->update();
    }
    emit markerToggled();
}

void NoteTextEdit::breakOutOfList() {
    QTextCursor cursor = textCursor();
    cursor.insertBlock();
    const QTextBlock block = cursor.block();
    if (QTextList *lst = block.textList()) {
        lst->remove(block);
    }
    cursor.setBlockFormat(QTextBlockFormat());
    QTextCharFormat cf = cursor.charFormat();
    if (cf.fontStrikeOut()) {
        cf.setFontStrikeOut(false);
        cursor.setCharFormat(cf);
        setCurrentCharFormat(cf);
    }
    setTextCursor(cursor);
    syncCursorFormatForTask();
}

void NoteTextEdit::changeListIndent(bool increase) {
    QTextCursor cursor = textCursor();
    if (!cursor.currentList()) {
        return;
    }
    const int startPos = cursor.selectionStart();
    const int endPos = cursor.selectionEnd();
    const QTextBlock startBlock = document()->findBlock(startPos);
    const QTextBlock endBlock = document()->findBlock(endPos);

    cursor.beginEditBlock();
    for (QTextBlock block = startBlock; block.isValid(); block = block.next()) {
        if (QTextList *currentList = block.textList()) {
            const int currentIndent = currentList->format().indent();
            const int newIndent = currentIndent + (increase ? 1 : -1);
            if (newIndent < 1) {
                currentList->remove(block);
                QTextCursor(block).setBlockFormat(QTextBlockFormat());
            } else {
                const auto currentStyle = richtext::orderedListStyle(currentList->format());
                if (currentStyle.has_value()) {
                    QTextList *targetList = nullptr;
                    if (!increase) {
                        for (QTextBlock prev = block.previous(); prev.isValid();
                             prev = prev.previous()) {
                            QTextList *tl = prev.textList();
                            if (tl && richtext::orderedListStyle(tl->format()).has_value()) {
                                if (tl->format().indent() == newIndent) {
                                    targetList = tl;
                                    break;
                                } else if (tl->format().indent() < newIndent) {
                                    break;
                                }
                            }
                        }
                    } else {
                        const QTextBlock prev = block.previous();
                        if (prev.isValid()) {
                            QTextList *tl = prev.textList();
                            if (tl && richtext::orderedListStyle(tl->format()).has_value() &&
                                tl->format().indent() == newIndent) {
                                targetList = tl;
                            }
                        }
                    }
                    if (targetList) {
                        targetList->add(block);
                    } else {
                        QTextCursor c(block);
                        QTextListFormat newFmt;
                        newFmt.setIndent(newIndent);
                        richtext::hideNativeOrderedMarker(newFmt, *currentStyle);
                        c.createList(newFmt);
                    }
                } else {
                    QTextCursor c(block);
                    QTextListFormat newFmt;
                    newFmt.setIndent(newIndent);
                    richtext::hideNativeListMarker(newFmt);
                    c.createList(newFmt);
                }
            }
        }
        if (block == endBlock) {
            break;
        }
    }
    richtext::normalizeListHierarchy(document());
    cursor.endEditBlock();
    refreshCheckedTaskFade();
    viewport()->update();
}

}  // namespace washi
