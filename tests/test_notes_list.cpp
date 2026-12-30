#include <QApplication>
#include <QDate>
#include <QDateTime>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QTemporaryDir>
#include <QtTest>

#include <memory>

#include "app_identity.h"
#include "config.h"
#include "notes_list.h"
#include "storage.h"
#include "utils.h"

class NotesListTest : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(m_tempDir.isValid());
        qputenv("XDG_CONFIG_HOME", m_tempDir.filePath(QStringLiteral("cfg")).toUtf8());
        qputenv("XDG_DATA_HOME", m_tempDir.filePath(QStringLiteral("data")).toUtf8());
        washi::initializeApplication(
            *qApp,
            QStringLiteral("washi"),
            QStringLiteral("washi-test-notes-list"),
            QStringLiteral("Washi Test"),
            QStringLiteral("washi-test-notes-list"));
    }

    void init() {
        m_db = std::make_shared<washi::storage::NoteDatabase>(
            m_tempDir.filePath(QStringLiteral("notes_%1.db").arg(++m_dbCounter)));
        washi::storage::setDb(m_db);
        const auto s = washi::appSettings();
        s->clear();
        s->sync();
    }

    void cleanup() {
        washi::storage::setDb(nullptr);
        m_db.reset();
    }

    void formatNoteDateAndPlainSnippet() {
        const QDate today(2026, 12, 22);
        const QDateTime todayLocal(today, QTime(9, 30, 0));
        QCOMPARE(washi::formatNoteDate(todayLocal.toString(Qt::ISODate), today), QStringLiteral("Today"));

        const QDate sameYear(2026, 10, 2);
        const QDateTime sameYearLocal(sameYear, QTime(12, 0, 0));
        QCOMPARE(washi::formatNoteDate(sameYearLocal.toString(Qt::ISODate), today), QStringLiteral("Oct 2"));

        const QDate priorYear(2025, 10, 2);
        const QDateTime priorYearLocal(priorYear, QTime(12, 0, 0));
        QCOMPARE(
            washi::formatNoteDate(priorYearLocal.toString(Qt::ISODate), today),
            QStringLiteral("Oct 2, 2025"));

        QCOMPARE(washi::formatNoteDate(QString(), today), QString());

        const QString snippet = washi::getPlainSnippet(
            QStringLiteral("<p>First line</p><p>   </p><p>Second <b>bold</b> line</p>"), 240);
        QCOMPARE(snippet, QStringLiteral("First line\nSecond bold line"));

        const QString longText = QStringLiteral("<p>%1</p>").arg(QString(300, QLatin1Char('x')));
        const QString trunc = washi::getPlainSnippet(longText, 20);
        QVERIFY(trunc.endsWith(QStringLiteral("\u2026")));
        QVERIFY(trunc.size() <= 21);
    }

    void loadsFiltersSearchesAndUpdatesCards() {
        washi::storage::NoteRecord r1;
        r1.id = QStringLiteral("n1");
        r1.title = QStringLiteral("Shopping List");
        r1.content = QStringLiteral("<p>Buy milk and bread</p>");
        r1.theme = QStringLiteral("yellow");
        r1.lastEdited = QStringLiteral("2026-12-22T10:00:00");
        r1.isOpen = true;
        m_db->saveNote(r1, true);

        washi::storage::NoteRecord r2;
        r2.id = QStringLiteral("n2");
        r2.title = QStringLiteral("Work Plan");
        r2.content = QStringLiteral("<p>Finish milestone 5</p>");
        r2.theme = QStringLiteral("blue");
        r2.lastEdited = QStringLiteral("2026-12-21T09:00:00");
        r2.isOpen = false;
        m_db->saveNote(r2, false);

        washi::NotesListWindow win;
        win.refreshNotes();
        win.show();
        QApplication::processEvents();

        QCOMPARE(win.totalLoadedCount(), 2);
        QCOMPARE(win.visibleCardCount(), 2);
        QVERIFY(win.cards().at(0)->isOpen());
        QVERIFY(!win.cards().at(1)->isOpen());

        QSignalSpy openSpy(&win, &washi::NotesListWindow::noteOpenRequested);
        QTest::mouseClick(win.cards().at(1), Qt::LeftButton);
        QCOMPARE(openSpy.count(), 1);
        QCOMPARE(openSpy.takeFirst().at(0).toString(), QStringLiteral("n2"));
        QVERIFY(win.cards().at(1)->isOpen());

        win.updateNoteOpenState(QStringLiteral("n1"), false);
        QVERIFY(!win.cards().at(0)->isOpen());

        win.setSearchText(QStringLiteral("milestone"));
        win.filterNow();
        QCOMPARE(win.visibleCardCount(), 1);

        QTest::keyClick(&win, Qt::Key_Escape);
        QVERIFY(win.searchInput()->text().isEmpty());
        QCOMPARE(win.visibleCardCount(), 2);

        win.setDeleteConfirmCallback([](const QString &) { return true; });
        QSignalSpy deleteSpy(&win, &washi::NotesListWindow::noteDeleteRequested);
        QVERIFY(win.confirmDeleteNote(QStringLiteral("n2")));
        Q_UNUSED(deleteSpy);

        win.close();
        QApplication::processEvents();
        QVERIFY(!washi::appSettings()->value(QStringLiteral("notes_list_window_geometry")).toByteArray().isEmpty());
    }

    void paginatesLargeLibrary() {
        for (int i = 0; i < 125; ++i) {
            washi::storage::NoteRecord rec;
            rec.id = QStringLiteral("bulk_%1").arg(i, 3, 10, QLatin1Char('0'));
            rec.title = QStringLiteral("Note %1").arg(i);
            rec.content = QStringLiteral("<p>Body item %1</p>").arg(i);
            rec.lastEdited = QStringLiteral("2026-12-01T00:00:%1").arg(i % 60, 2, 10, QLatin1Char('0'));
            rec.isOpen = false;
            m_db->saveNote(rec, false);
        }

        washi::NotesListWindow win;
        win.refreshNotes();
        win.show();
        QApplication::processEvents();

        QCOMPARE(win.totalLoadedCount(), 125);
        QCOMPARE(win.visibleCardCount(), washi::config::kNotesListCardPageSize);
        QVERIFY(!win.loadMoreButton()->isHidden());
        QCOMPARE(win.loadMoreButton()->text(), QStringLiteral("Show 25 more notes"));

        win.loadMoreButton()->click();
        QApplication::processEvents();
        QCOMPARE(win.visibleCardCount(), 125);
        QVERIFY(win.loadMoreButton()->isHidden());

        win.close();
        QApplication::processEvents();
    }

    void cardsAlignWithSearchBarRightEdgeWithAndWithoutScrollbar() {
        auto verifyAlignment = [](washi::NotesListWindow &win) {
            QVERIFY(!win.cards().isEmpty());
            washi::NoteCardWidget *card = win.cards().first();
            QWidget *container = win.container();
            QVERIFY(container != nullptr);

            const int searchLeft =
                win.searchInput()->mapTo(container, QPoint(0, 0)).x();
            const int searchRight =
                win.searchInput()->mapTo(container, QPoint(win.searchInput()->width() - 1, 0)).x();
            const int cardLeft = card->mapTo(container, QPoint(0, 0)).x();
            const int cardRight =
                card->mapTo(container, QPoint(card->width() - 1, 0)).x();

            QCOMPARE(cardLeft, searchLeft);
            QVERIFY2(
                std::abs(cardRight - searchRight) <= 1,
                qPrintable(QStringLiteral("cardRight=%1 searchRight=%2")
                               .arg(cardRight)
                               .arg(searchRight)));
        };

        // Case 1: Few notes (no vertical scrollbar)
        for (int i = 0; i < 2; ++i) {
            washi::storage::NoteRecord rec;
            rec.id = QStringLiteral("align_few_%1").arg(i);
            rec.title = QStringLiteral("Few %1").arg(i);
            rec.content = QStringLiteral("<p>Short body %1</p>").arg(i);
            rec.lastEdited = QStringLiteral("2026-12-22T01:0%1:00").arg(i);
            m_db->saveNote(rec, true);
        }
        {
            washi::NotesListWindow win;
            win.refreshNotes();
            win.show();
            QApplication::processEvents();
            QCOMPARE(win.scrollArea()->verticalScrollBar()->maximum(), 0);
            verifyAlignment(win);
            win.close();
        }

        // Case 2: Many notes (vertical scrollbar active)
        for (int i = 2; i < 30; ++i) {
            washi::storage::NoteRecord rec;
            rec.id = QStringLiteral("align_many_%1").arg(i);
            rec.title = QStringLiteral("Many %1").arg(i);
            rec.content = QStringLiteral("<p>Body item %1</p>").arg(i);
            rec.lastEdited = QStringLiteral("2026-12-22T02:%1:00").arg(i, 2, 10, QLatin1Char('0'));
            m_db->saveNote(rec, true);
        }
        {
            washi::NotesListWindow win;
            win.refreshNotes();
            win.show();
            QApplication::processEvents();
            QVERIFY(win.scrollArea()->verticalScrollBar()->maximum() > 0);
            verifyAlignment(win);
            win.close();
        }
    }

private:
    QTemporaryDir m_tempDir;
    std::shared_ptr<washi::storage::NoteDatabase> m_db;
    int m_dbCounter = 0;
};

QTEST_MAIN(NotesListTest)
#include "test_notes_list.moc"
