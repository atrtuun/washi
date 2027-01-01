#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QtTest>

#include "storage.h"

class StorageTest : public QObject {
    Q_OBJECT

private slots:
    void crudAndWalRoundTrip() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString dbPath = QDir(tmp.path()).filePath(QStringLiteral("test.db"));

        washi::storage::NoteDatabase db(dbPath);
        QCOMPARE(db.countNotes(), 0);

        washi::storage::NoteRecord rec1;
        rec1.id = QStringLiteral("note-1");
        rec1.content = QStringLiteral("<p>Hello <b>Washi</b></p>");
        rec1.geometry = QByteArray("\x01\xd9\xd0\xcb\x00\x03", 6);
        rec1.theme = QStringLiteral("charcoal");
        rec1.collapsed = false;
        rec1.title = QStringLiteral("First Note");
        rec1.lastEdited = QStringLiteral("2026-12-21T10:00:00+00:00");
        rec1.pinned = true;
        rec1.decorated = QStringLiteral("checklist");
        rec1.decoratorSize = 0.42;
        rec1.decoratorOpacity = 0.75;
        rec1.decoratorAnchor = QStringLiteral("top_left");
        rec1.decoratorFlipH = true;
        rec1.decoratorFlipV = false;
        rec1.expandedWidth = 440;
        rec1.expandedHeight = 460;
        rec1.keepOnDesktop = true;
        db.saveNote(rec1);

        washi::storage::NoteRecord rec2;
        rec2.id = QStringLiteral("note-2");
        rec2.content = QStringLiteral("<p>Closed note</p>");
        rec2.lastEdited = QStringLiteral("2026-12-21T11:00:00+00:00");
        db.saveNote(rec2, false);

        QCOMPARE(db.countNotes(), 2);

        const auto loaded1 = db.getNote(QStringLiteral("note-1"));
        QVERIFY(loaded1.has_value());
        QCOMPARE(loaded1->theme, QStringLiteral("charcoal"));
        QCOMPARE(loaded1->geometry, rec1.geometry);
        QCOMPARE(loaded1->title.value_or(QString()), QStringLiteral("First Note"));
        QCOMPARE(loaded1->pinned, true);
        QCOMPARE(loaded1->decorated, QStringLiteral("checklist"));
        QVERIFY(qAbs(loaded1->decoratorSize - 0.42) < 1e-6);
        QCOMPARE(loaded1->decoratorFlipH, true);
        QCOMPARE(loaded1->expandedWidth, 440);
        QCOMPARE(loaded1->keepOnDesktop, true);
        QCOMPARE(loaded1->isOpen, true);

        // Updating without isOpenOverride preserves existing is_open=0 on note-2
        rec2.content = QStringLiteral("<p>Updated closed note</p>");
        db.saveNote(rec2, std::nullopt);
        const auto loaded2 = db.getNote(QStringLiteral("note-2"));
        QVERIFY(loaded2.has_value());
        QCOMPARE(loaded2->isOpen, false);
        QCOMPARE(loaded2->decorated, QStringLiteral("none"));

        const auto openNotes = db.getAllNotes(std::nullopt, true);
        QCOMPARE(openNotes.size(), 1);
        QCOMPARE(openNotes.first().id, QStringLiteral("note-1"));

        db.setNoteOpenStatus(QStringLiteral("note-2"), true);
        QCOMPARE(db.getAllNotes(1, true).size(), 1);
        QCOMPARE(db.getAllNotes(1, true).first().id, QStringLiteral("note-2"));

        db.deleteNote(QStringLiteral("note-1"));
        QCOMPARE(db.countNotes(), 1);
        QVERIFY(!db.getNote(QStringLiteral("note-1")).has_value());
        db.close();
    }

    void walCheckpointsAndTruncatesOnClose() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString dbPath = QDir(tmp.path()).filePath(QStringLiteral("wal_close.db"));
        const QString walPath = dbPath + QStringLiteral("-wal");

        {
            washi::storage::NoteDatabase db(dbPath);
            for (int i = 0; i < 5; ++i) {
                washi::storage::NoteRecord rec;
                rec.id = QStringLiteral("wal-%1").arg(i);
                rec.content = QStringLiteral("<p>Note %1</p>").arg(i);
                rec.title = QStringLiteral("Title %1").arg(i);
                db.saveNote(rec, true);
            }
            QCOMPARE(db.countNotes(), 5);
            db.close();
        }

        QVERIFY(!QFileInfo::exists(walPath) || QFileInfo(walPath).size() == 0);

        washi::storage::NoteDatabase reopened(dbPath);
        QCOMPARE(reopened.countNotes(), 5);
        reopened.close();
    }

    void countAndClearDecoratorUpdatesMatchingOpenAndClosedNotes() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString dbPath = QDir(tmp.path()).filePath(QStringLiteral("decorators.db"));
        washi::storage::NoteDatabase db(dbPath);

        const QString victimId = QStringLiteral("custom:sticker_a_123.png");
        const QString otherId = QStringLiteral("custom:sticker_b_456.png");

        washi::storage::NoteRecord n1;
        n1.id = QStringLiteral("n1");
        n1.content = QStringLiteral("<p>Open 1</p>");
        n1.decorated = victimId;
        n1.decoratorFlipH = true;
        n1.decoratorFlipV = true;
        db.saveNote(n1, true);

        washi::storage::NoteRecord n2;
        n2.id = QStringLiteral("n2");
        n2.content = QStringLiteral("<p>Closed 2</p>");
        n2.decorated = victimId;
        n2.decoratorFlipH = true;
        n2.decoratorFlipV = false;
        db.saveNote(n2, false);

        washi::storage::NoteRecord n3;
        n3.id = QStringLiteral("n3");
        n3.content = QStringLiteral("<p>Other 3</p>");
        n3.decorated = otherId;
        n3.decoratorFlipH = true;
        db.saveNote(n3, true);

        QCOMPARE(db.countNotesUsingDecorator(victimId), 2);
        QCOMPARE(db.countNotesUsingDecorator(otherId), 1);
        QCOMPARE(db.countNotesUsingDecorator(QStringLiteral("custom:missing.png")), 0);

        QCOMPARE(db.clearDecorator(victimId), 2);
        QCOMPARE(db.countNotesUsingDecorator(victimId), 0);
        QCOMPARE(db.countNotesUsingDecorator(otherId), 1);

        const auto loaded1 = db.getNote(QStringLiteral("n1"));
        const auto loaded2 = db.getNote(QStringLiteral("n2"));
        const auto loaded3 = db.getNote(QStringLiteral("n3"));
        QVERIFY(loaded1.has_value() && loaded2.has_value() && loaded3.has_value());
        QCOMPARE(loaded1->decorated, QStringLiteral("none"));
        QVERIFY(!loaded1->decoratorFlipH);
        QVERIFY(!loaded1->decoratorFlipV);
        QCOMPARE(loaded2->decorated, QStringLiteral("none"));
        QVERIFY(!loaded2->decoratorFlipH);
        QVERIFY(!loaded2->decoratorFlipV);
        QCOMPARE(loaded3->decorated, otherId);
        QVERIFY(loaded3->decoratorFlipH);
        db.close();
    }

    void realSnapNotesDbCompatibility() {
        const QString snapDb = QDir::homePath() +
            QStringLiteral("/snap/washi/current/.local/share/washi/washi/notes.db");
        if (!QFile::exists(snapDb)) {
            QSKIP("Real Snap notes.db not present on this machine");
        }

        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString copyDb = QDir(tmp.path()).filePath(QStringLiteral("notes.db"));
        QVERIFY(QFile::copy(snapDb, copyDb));
        for (const QString &suffix : {QStringLiteral("-wal"), QStringLiteral("-shm")}) {
            if (QFile::exists(snapDb + suffix)) {
                QFile::copy(snapDb + suffix, copyDb + suffix);
            }
        }

        washi::storage::NoteDatabase db(copyDb);
        const auto notes = db.getAllNotes(50, true);
        QVERIFY(notes.size() >= 1);
        for (const auto &n : notes) {
            QVERIFY(!n.id.isEmpty());
            QVERIFY(!n.geometry.isEmpty());
            QVERIFY(!n.theme.isEmpty());
        }
        db.close();
    }
};

QTEST_MAIN(StorageTest)
#include "test_storage.moc"
