#pragma once

#include <QColor>
#include <QContextMenuEvent>
#include <QFont>
#include <QFontMetrics>
#include <QKeyEvent>
#include <QMimeData>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPoint>
#include <QPointF>
#include <QRectF>
#include <QShortcut>
#include <QString>
#include <QTextBlock>
#include <QTextBlockFormat>
#include <QTextCursor>
#include <QTextEdit>
#include <QTextFormat>
#include <QTextFragment>

#include <optional>
#include <tuple>

namespace washi {

inline constexpr int kCheckedFadeProp = QTextFormat::UserProperty + 3;
inline constexpr int kMarkerTextSpaces = 2;

QString stripFontSizes(const QString &html);
bool isChecklistBlock(const QTextBlock &block);
bool cursorInChecklist(const QTextCursor &cursor);

class NoteTextEdit : public QTextEdit {
    Q_OBJECT
public:
    explicit NoteTextEdit(QWidget *parent = nullptr);

    bool isStrikethrough(const QTextCursor &cursor) const;
    bool isStrikethrough(const QTextBlock &block) const;
    bool isStrikethrough(const QTextFragment &fragment) const;

    void convertNativeStrikeToCustom();

    QString toHtml() const;
    void setHtml(const QString &html);

    Q_INVOKABLE bool canPastePlainText() const;
    Q_INVOKABLE bool pastePlainText();

    void setListMarkerColor(const QString &color, const QString &background = {});
    void hideNativeListMarkers();
    bool clearOrphanedListFormat(const QList<QTextBlock> &blocks);
    bool refreshCheckedTaskFade();
    void syncChecklistStrikethrough();
    bool toggleCurrentChecklistItems();

    std::optional<QTextBlock> markerBlockAt(const QPoint &pos) const;
    std::optional<QRectF> checkboxRectForBlock(const QTextBlock &block) const;
    std::optional<std::tuple<QPointF, QString, QFont>> orderedMarkerAnchor(
        const QTextBlock &block) const;

signals:
    void markerToggled();

protected:
    QMimeData *createMimeDataFromSelection() const override;
    void insertFromMimeData(const QMimeData *source) override;
    void paintEvent(QPaintEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;

private slots:
    void syncCursorFormatForTask();

private:
    static bool stripDefaultPlainBlockProperties(QTextBlockFormat &fmt);
    void cleanLoadedBlockFormats();
    bool selectionNeedsCustomHtmlExport() const;
    QColor checkedTaskTextColor() const;
    bool setBlockCheckedFade(const QTextBlock &block, const QColor &fadeColor);
    static void mergeFragmentColor(
        const QTextBlock &block,
        const QTextFragment &frag,
        const QColor *color,
        bool fade);
    void clearOrphanedListFormatAfterEdit();
    QFont markerFont(const QTextBlock &block) const;
    static double bulletSizeForFont(const QFont &font);
    static std::pair<double, double> bulletGlyphGeometry(
        double textLeft, double textGap, double baseSize, int indent);
    static void paintListGlyph(
        QPainter &painter, double centerX, double centerY, double size, int indent);
    void paintCheckMarker(
        QPainter &painter,
        const QRectF &rect,
        QTextBlockFormat::MarkerType marker,
        const QColor &inkColor);
    void resetNewListItemFormat(QTextCursor &cursor);
    bool tryMarkdownListTrigger(QTextCursor &cursor);
    void applyMarkerState(const QTextBlock &block, QTextBlockFormat::MarkerType newMarker);
    void toggleMarker(const QTextBlock &block);
    void backspaceListItem(QTextCursor &cursor);
    void breakOutOfList();
    void changeListIndent(bool increase);

    bool m_syncingStrike = false;
    bool m_pressedMarker = false;
    std::optional<QColor> m_listMarkerColor;
    std::optional<QColor> m_noteBackgroundColor;
    QShortcut *m_pastePlainShortcut = nullptr;
};

}  // namespace washi
