#include <QApplication>
#include <QClipboard>
#include <QKeyEvent>
#include <QMimeData>
#include <QMouseEvent>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextList>
#include <QtTest>

#include "richtext.h"
#include "text_edit.h"

class RichtextAndEditorTest : public QObject {
    Q_OBJECT

private slots:
    void orderedMarkerAndSanitization() {
        QCOMPARE(washi::richtext::orderedMarkerText(QTextListFormat::ListDecimal, 1), QStringLiteral("1."));
        QCOMPARE(washi::richtext::orderedMarkerText(QTextListFormat::ListLowerAlpha, 27), QStringLiteral("aa."));
        QCOMPARE(washi::richtext::orderedMarkerText(QTextListFormat::ListUpperRoman, 4), QStringLiteral("IV."));

        const QString dirty =
            QStringLiteral("<p style='background-color:black;font-size:28pt;color:red;'>"
                           "<b>Bold</b> <a href='https://x.com'><u>Link</u></a> "
                           "<span style='text-decoration:line-through;'>Struck</span></p>");
        const QString clean = washi::richtext::sanitizedHtml(dirty);
        QVERIFY(!clean.contains(QStringLiteral("background-color")));
        QVERIFY(!clean.contains(QStringLiteral("28pt")));
        QVERIFY(clean.contains(QStringLiteral("Bold")));
        QVERIFY(clean.contains(QStringLiteral("line-through")));
    }

    void blankLineSingleEnterAfterHtmlReload() {
        washi::NoteTextEdit editor;
        editor.setHtml(QStringLiteral(
            "<p style=\"margin-top:4px; -qt-block-indent:0; text-indent:0px;\"><br /></p>"));
        QCOMPARE(editor.document()->blockCount(), 1);
        QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
        QCoreApplication::sendEvent(&editor, &enter);
        QCOMPARE(editor.document()->blockCount(), 2);
    }

    void markdownTriggersAndNestedListsAndChecklists() {
        washi::NoteTextEdit editor;

        // "- " then "[ ] " promotes bullet into unchecked checklist
        editor.setPlainText(QStringLiteral("-"));
        QTextCursor c = editor.textCursor();
        c.movePosition(QTextCursor::End);
        editor.setTextCursor(c);
        QKeyEvent space(QEvent::KeyPress, Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
        QCoreApplication::sendEvent(&editor, &space);
        QVERIFY(editor.textCursor().currentList() != nullptr);
        QVERIFY(!washi::isChecklistBlock(editor.textCursor().block()));

        editor.insertPlainText(QStringLiteral("[ ]"));
        QCoreApplication::sendEvent(&editor, &space);
        QVERIFY(washi::isChecklistBlock(editor.textCursor().block()));
        QCOMPARE(editor.textCursor().block().blockFormat().marker(),
                 QTextBlockFormat::MarkerType::Unchecked);

        // Ctrl+Enter toggles checklist item and applies checked fade
        QKeyEvent ctrlEnter(QEvent::KeyPress, Qt::Key_Return, Qt::ControlModifier);
        QCoreApplication::sendEvent(&editor, &ctrlEnter);
        QCOMPARE(editor.textCursor().block().blockFormat().marker(),
                 QTextBlockFormat::MarkerType::Checked);

        // Enter after checked task starts unchecked item with plain format
        editor.insertPlainText(QStringLiteral("Task 1"));
        QTextCharFormat boldFmt;
        boldFmt.setFontWeight(QFont::Bold);
        editor.mergeCurrentCharFormat(boldFmt);
        QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
        QCoreApplication::sendEvent(&editor, &enter);
        QCOMPARE(editor.textCursor().block().blockFormat().marker(),
                 QTextBlockFormat::MarkerType::Unchecked);
        QVERIFY(editor.currentCharFormat().fontWeight() < QFont::Bold);

        // Tab indents to level 2, empty nested Enter step-outdents back to level 1
        QKeyEvent tab(QEvent::KeyPress, Qt::Key_Tab, Qt::NoModifier);
        QCoreApplication::sendEvent(&editor, &tab);
        QCOMPARE(editor.textCursor().currentList()->format().indent(), 2);
        QCoreApplication::sendEvent(&editor, &enter);
        QCOMPARE(editor.textCursor().currentList()->format().indent(), 1);

        // Shift+Enter breaks out of list cleanly
        QKeyEvent shiftEnter(QEvent::KeyPress, Qt::Key_Return, Qt::ShiftModifier);
        QCoreApplication::sendEvent(&editor, &shiftEnter);
        QVERIFY(editor.textCursor().currentList() == nullptr);
    }

    void orderedListAndStrikethroughRoundTripAndMyanmarPaint() {
        washi::NoteTextEdit editor;
        editor.resize(300, 200);
        editor.setPlainText(QStringLiteral("1."));
        QTextCursor c = editor.textCursor();
        c.movePosition(QTextCursor::End);
        editor.setTextCursor(c);
        QKeyEvent space(QEvent::KeyPress, Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
        QCoreApplication::sendEvent(&editor, &space);
        QVERIFY(editor.textCursor().currentList() != nullptr);
        QVERIFY(washi::richtext::isOrderedListFormat(editor.textCursor().currentList()->format()));

        editor.insertPlainText(QString::fromUtf8("မြန်မာစာ နမူနာ"));
        const QString exported = editor.toHtml();
        QVERIFY(exported.contains(QStringLiteral("<ol")));
        QVERIFY(!exported.contains(QStringLiteral("font-size")));

        // Verify checkbox click vs text click hit-test
        editor.clear();
        editor.setPlainText(QStringLiteral("[]"));
        c = editor.textCursor();
        c.movePosition(QTextCursor::End);
        editor.setTextCursor(c);
        QCoreApplication::sendEvent(&editor, &space);
        editor.insertPlainText(QStringLiteral("Click target"));
        editor.show();
        QApplication::processEvents();

        const QTextBlock blk = editor.document()->begin();
        const auto boxRect = editor.checkboxRectForBlock(blk);
        QVERIFY(boxRect.has_value());
        const QPoint boxCenter = boxRect->center().toPoint();
        QVERIFY(editor.markerBlockAt(boxCenter).has_value());

        QMouseEvent pressBox(
            QEvent::MouseButtonPress,
            QPointF(boxCenter),
            QPointF(boxCenter),
            Qt::LeftButton,
            Qt::LeftButton,
            Qt::NoModifier);
        QCoreApplication::sendEvent(editor.viewport(), &pressBox);
        QCOMPARE(blk.blockFormat().marker(), QTextBlockFormat::MarkerType::Checked);

        // Paint smoke check with Myanmar text and checkbox
        editor.grab();

        // Plain paste via Ctrl+Shift+V strips HTML tags
        auto *mime = new QMimeData();
        mime->setHtml(QStringLiteral("<b>Formatted</b>"));
        mime->setText(QStringLiteral("PlainOnly"));
        QApplication::clipboard()->setMimeData(mime);
        QVERIFY(editor.canPastePlainText());
        editor.clear();
        QVERIFY(editor.pastePlainText());
        QCOMPARE(editor.toPlainText(), QStringLiteral("PlainOnly"));
    }
};

QTEST_MAIN(RichtextAndEditorTest)
#include "test_richtext_and_editor.moc"
