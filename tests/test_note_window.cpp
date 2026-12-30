#include <QApplication>
#include <QImage>
#include <QMouseEvent>
#include <QPalette>
#include <QPointer>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTextList>
#include <QtTest>

#include <memory>

#include "collapsed_circle.h"
#include "config.h"
#include "note_widgets.h"
#include "note_window.h"
#include "richtext.h"
#include "storage.h"
#include "text_edit.h"
#include "theme.h"

using namespace washi;

class NoteWindowTest : public QObject {
    Q_OBJECT

private:
    QTemporaryDir m_tempDir;

private slots:
    void initTestCase() {
        QVERIFY(m_tempDir.isValid());
        storage::setDb(
            std::make_shared<storage::NoteDatabase>(m_tempDir.filePath(QStringLiteral("notes.db"))));
    }

    void cleanupTestCase() {
        storage::setDb(nullptr);
    }

    void geometryHelpersClampAndAvoidOverlap() {
        const QString plain = plainTextFromContent(
            QStringLiteral("<head><style>body{}</style></head><p>Hello&nbsp;<b>World</b></p><p>Two&#33;</p>"));
        QCOMPARE(plain, QStringLiteral("Hello World\nTwo!\n"));

        const QRect avail(0, 0, 1280, 800);
        const QRect rightEdgeExpanded(1280 - 440, 20, 440, 440);
        const QString anchor = chooseCollapseAnchor(rightEdgeExpanded, avail);
        QCOMPARE(anchor, QStringLiteral("top_left"));

        const QRect circleR = circleRectForExpanded(rightEdgeExpanded, avail, anchor);
        const int g = config::kShadowGutter;
        const QRect circleVis = circleR.adjusted(g, g, -g, -g);
        QVERIFY(avail.contains(circleVis));
        QVERIFY(!circleVis.intersects(rightEdgeExpanded.adjusted(g, g, -g, -g)));

        const QString expAnchor = chooseExpandAnchor(circleR, QSize(440, 440), avail);
        const QRect expR = expandedRectForCircle(circleR, QSize(440, 440), avail, expAnchor);
        QVERIFY(avail.contains(expR.adjusted(g, g, -g, -g)));
        QVERIFY(!expR.adjusted(g, g, -g, -g).intersects(circleVis));

        const QRect noteVis(800, 100, 400, 400);
        const QRect pickerR = decoratorPickerRect(noteVis, QSize(260, 320), avail, circleVis);
        QVERIFY(avail.contains(pickerR));
        QVERIFY(!pickerR.intersects(circleVis));
    }

    void lazyCollapsedAndUnfocusedDesktopChromeConstruction() {
        StickyNoteInit collapsedInit;
        collapsedInit.noteId = QStringLiteral("collapsed-1");
        collapsedInit.content = QStringLiteral("<p>Alpha note</p>");
        collapsedInit.collapsed = true;
        collapsedInit.autoCollapseOnBlur = true;

        StickyNote collapsedNote(collapsedInit);
        QVERIFY(collapsedNote.isCollapsed());
        QVERIFY(!collapsedNote.expandedUiBuilt());
        QVERIFY(!collapsedNote.isEmpty());
        QCOMPARE(collapsedNote.title(), QStringLiteral("Alpha note"));
        QVERIFY(collapsedNote.liveCircleWindow() != nullptr);

        collapsedNote.toggleCollapse();
        QApplication::processEvents();
        QVERIFY(!collapsedNote.isCollapsed());
        QVERIFY(collapsedNote.expandedUiBuilt());
        QVERIFY(collapsedNote.textEdit()->toPlainText().contains(QStringLiteral("Alpha note")));
        collapsedNote.close();

        StickyNoteInit desktopInit;
        desktopInit.noteId = QStringLiteral("desktop-1");
        desktopInit.content = QStringLiteral("Keep me light");
        desktopInit.keepOnDesktop = true;
        desktopInit.autoCollapseOnBlur = true;

        StickyNote desktopNote(desktopInit);
        QVERIFY(!desktopNote.isFocused());
        QVERIFY(desktopNote.expandedUiBuilt());
        QVERIFY(!desktopNote.titleBar()->controlsBuilt());
        QVERIFY(!desktopNote.formatBar()->buttonsBuilt());
        QVERIFY(desktopNote.liveCircleWindow() == nullptr);

        desktopNote.present(false, false);
        QApplication::processEvents();
        QVERIFY(!desktopNote.titleBar()->controlsBuilt());
        QVERIFY(desktopNote.liveCircleWindow() == nullptr);

        desktopNote.setFocused(true);
        QApplication::processEvents();
        QVERIFY(desktopNote.titleBar()->controlsBuilt());
        QVERIFY(desktopNote.formatBar()->buttonsBuilt());
        QVERIFY(desktopNote.liveCircleWindow() != nullptr);
        desktopNote.close();
    }

    void formattingAndListCommandsAndFindBar() {
        StickyNoteInit init;
        init.autoCollapseOnBlur = false;
        StickyNote note(init);
        note.show();
        note.setFocused(true);
        QApplication::processEvents();

        note.textEdit()->setPlainText(QStringLiteral("alpha beta\nalpha gamma"));
        note.textEdit()->selectAll();

        note.formatBar()->boldBtn()->click();
        QVERIFY(note.textEdit()->currentCharFormat().fontWeight() >= QFont::Bold);

        note.formatBar()->italicBtn()->click();
        QVERIFY(note.textEdit()->currentCharFormat().fontItalic());

        note.formatBar()->underlineBtn()->click();
        QVERIFY(note.textEdit()->currentCharFormat().fontUnderline());

        note.formatBar()->strikeBtn()->click();
        QVERIFY(note.textEdit()->isStrikethrough(note.textEdit()->textCursor()));

        note.formatBar()->bulletBtn()->click();
        QVERIFY(note.textEdit()->textCursor().currentList() != nullptr);
        QVERIFY(note.formatBar()->bulletBtn()->isChecked());

        note.formatBar()->numberedBtn()->click();
        QVERIFY(richtext::isOrderedListFormat(note.textEdit()->textCursor().currentList()->format()));
        QVERIFY(note.formatBar()->numberedBtn()->isChecked());

        note.formatBar()->checklistBtn()->click();
        QVERIFY(cursorInChecklist(note.textEdit()->textCursor()));
        QVERIFY(!note.formatBar()->strikeBtn()->isEnabled());

        note.formatBar()->checklistBtn()->click();
        QVERIFY(note.textEdit()->textCursor().currentList() == nullptr);

        // FindBar search/next/prev/close
        note.openFindBar();
        QVERIFY(note.findBar()->isVisible());
        note.findBar()->setQuery(QStringLiteral("alpha"));
        QCOMPARE(note.findBar()->countLabel()->text(), QStringLiteral("1/2"));
        note.findNext();
        QCOMPARE(note.findBar()->countLabel()->text(), QStringLiteral("2/2"));
        note.findPrevious();
        QCOMPARE(note.findBar()->countLabel()->text(), QStringLiteral("1/2"));
        note.closeFindBar(true);
        QVERIFY(!note.findBar()->isVisible());
        QVERIFY(note.textEdit()->extraSelections().isEmpty());
        note.close();
    }

    void resizeFallbackAndSizeLock() {
        StickyNoteInit init;
        init.noteId = QStringLiteral("resize-1");
        init.content = QStringLiteral("Resizable");
        init.autoCollapseOnBlur = false;
        StickyNote note(init);
        note.show();
        note.setFocused(true);
        QApplication::processEvents();

        const QSize startSize = note.size();
        QCOMPARE(note.minimumSize(), startSize);
        QCOMPARE(note.maximumSize(), startSize);

        const QPoint brGlobal =
            note.mapToGlobal(QPoint(note.width() - config::kShadowGutter - 3,
                                    note.height() - config::kShadowGutter - 3));
        QMouseEvent press(
            QEvent::MouseButtonPress,
            note.mapFromGlobal(brGlobal),
            brGlobal,
            Qt::LeftButton,
            Qt::LeftButton,
            Qt::NoModifier);
        QCoreApplication::sendEvent(&note, &press);

        const QPoint movedGlobal = brGlobal + QPoint(40, 30);
        QMouseEvent move(
            QEvent::MouseMove,
            note.mapFromGlobal(movedGlobal),
            movedGlobal,
            Qt::NoButton,
            Qt::LeftButton,
            Qt::NoModifier);
        QCoreApplication::sendEvent(&note, &move);

        QMouseEvent release(
            QEvent::MouseButtonRelease,
            note.mapFromGlobal(movedGlobal),
            movedGlobal,
            Qt::LeftButton,
            Qt::NoButton,
            Qt::NoModifier);
        QCoreApplication::sendEvent(&note, &release);

        QCOMPARE(note.size(), startSize + QSize(40, 30));
        QCOMPARE(note.minimumSize(), note.size());
        QCOMPARE(note.maximumSize(), note.size());
        note.close();
    }

    void storageRoundTripAndAutoCollapseRule() {
        {
            StickyNoteInit init;
            init.noteId = QStringLiteral("persist-1");
            init.content = QStringLiteral("<p>Saved body</p>");
            init.theme = QStringLiteral("pink");
            init.title = QStringLiteral("Custom");
            init.keepOnDesktop = true;
            init.autoCollapseOnBlur = false;

            StickyNote note(init);
            note.show();
            note.save(true, true);
        }

        const auto rec = storage::getDb()->getNote(QStringLiteral("persist-1"));
        QVERIFY(rec.has_value());
        QCOMPARE(rec->theme, QStringLiteral("pink"));
        QCOMPARE(rec->title.value_or(QString()), QStringLiteral("Custom"));
        QVERIFY(rec->keepOnDesktop);
        QVERIFY(rec->content.contains(QStringLiteral("Saved body")));
        QVERIFY(rec->isOpen);

        StickyNoteInit blurInit;
        blurInit.noteId = QStringLiteral("blur-1");
        blurInit.content = QStringLiteral("Collapse me");
        blurInit.autoCollapseOnBlur = true;
        StickyNote blurNote(blurInit);
        blurNote.show();
        blurNote.activateWindow();
        QApplication::processEvents();
        QWidget otherWin;
        otherWin.show();
        otherWin.activateWindow();
        QApplication::processEvents();
        QTest::qWait(config::kAutoCollapseSettleMs + 40);
        QVERIFY(blurNote.isCollapsed());
        QVERIFY(!blurNote.isVisible());
        QVERIFY(blurNote.circleWindow()->isVisible());
        otherWin.close();
        blurNote.close();
    }

    void deleteDuringDeferredGeometryRestore() {
        QByteArray geoBlob;
        {
            StickyNoteInit srcInit;
            srcInit.noteId = QStringLiteral("geo-src");
            srcInit.content = QStringLiteral("Source");
            srcInit.autoCollapseOnBlur = false;
            StickyNote src(srcInit);
            src.setGeometry(120, 120, 340, 280);
            geoBlob = src.saveGeometry();
        }

        StickyNoteInit init;
        init.noteId = QStringLiteral("fast-delete");
        init.content = QStringLiteral("Ephemeral");
        init.geometryData = geoBlob;
        init.autoCollapseOnBlur = false;

        auto *note = new StickyNote(init);
        note->show();
        QApplication::processEvents();
        delete note;
        // Let the 50 ms showEvent deferred-geometry timer window pass cleanly.
        QTest::qWait(80);
    }

    void bodyContrastAndConsistentTopLeftPaddingUnderDarkAppPalette() {
        const QPalette origPal = qApp->palette();
        qApp->setPalette(washi::theme::darkPalette());

        StickyNoteInit init;
        init.noteId = QStringLiteral("contrast-1");
        init.theme = QStringLiteral("purple");
        init.content = QStringLiteral("MMMMMMMMMM");
        init.autoCollapseOnBlur = false;

        StickyNote note(init);
        note.show();
        note.setFocused(true);
        QApplication::processEvents();

        QCOMPARE(note.textEdit()->palette().color(QPalette::Text), QColor(QStringLiteral("#1a1a1a")));
        QVERIFY(note.textEdit()->styleSheet().contains(QStringLiteral("QTextEdit#noteBody")));

        const QRect vpGeo = note.textEdit()->viewport()->geometry();
        QCOMPARE(vpGeo.top(), vpGeo.left());
        QVERIFY(vpGeo.top() >= 10);

        const QImage img = note.textEdit()->viewport()->grab().toImage();
        int darkTextPixels = 0;
        for (int y = 0; y < img.height(); ++y) {
            for (int x = 0; x < img.width(); ++x) {
                if (qGray(img.pixel(x, y)) < 80) {
                    ++darkTextPixels;
                }
            }
        }
        QVERIFY2(darkTextPixels > 20, "Light purple note must render dark ink text, not white fallback");

        StickyNoteInit darkInit;
        darkInit.noteId = QStringLiteral("contrast-charcoal");
        darkInit.theme = QStringLiteral("charcoal");
        darkInit.content = QStringLiteral("Dark body");
        darkInit.autoCollapseOnBlur = false;
        StickyNote darkNote(darkInit);
        darkNote.show();
        QApplication::processEvents();
        QCOMPARE(darkNote.textEdit()->palette().color(QPalette::Text), QColor(QStringLiteral("#C9CDC6")));

        darkNote.close();
        note.close();
        qApp->setPalette(origPal);
    }

    void collapseReleasesNativeWindowAndExpandRestoresCleanly() {
        StickyNoteInit init;
        init.noteId = QStringLiteral("collapse-release-1");
        init.content = QStringLiteral("<p>Persist me</p>");
        init.autoCollapseOnBlur = false;
        init.expandedWidth = 360;
        init.expandedHeight = 280;

        StickyNote note(init);
        note.show();
        QApplication::processEvents();

        QVERIFY(note.windowHandle() != nullptr);
        QVERIFY(note.testAttribute(Qt::WA_WState_Created));

        note.toggleCollapse();
        QApplication::processEvents();

        QVERIFY(note.isCollapsed());
        QVERIFY(!note.isVisible());
        QVERIFY(note.windowHandle() == nullptr);
        QVERIFY(!note.testAttribute(Qt::WA_WState_Created));
        QVERIFY(note.liveCircleWindow() != nullptr && note.liveCircleWindow()->isVisible());

        note.toggleCollapse();
        QApplication::processEvents();

        QVERIFY(!note.isCollapsed());
        QVERIFY(note.isVisible());
        QVERIFY(note.windowHandle() != nullptr);
        QVERIFY(note.textEdit()->toPlainText().contains(QStringLiteral("Persist me")));

        // Rapid collapse followed immediately by expand before the queued release fires.
        note.toggleCollapse();
        QVERIFY(note.isCollapsed());
        note.toggleCollapse();
        QApplication::processEvents();

        QVERIFY(!note.isCollapsed());
        QVERIFY(note.isVisible());
        QVERIFY(note.windowHandle() != nullptr);

        note.close();
        QApplication::processEvents();
    }
};

QTEST_MAIN(NoteWindowTest)
#include "test_note_window.moc"
