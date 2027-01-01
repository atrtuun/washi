#include <QAction>
#include <QApplication>
#include <QDateTime>
#include <QFile>
#include <QImage>
#include <QMetaObject>
#include <QPointer>
#include <QTemporaryDir>
#include <QtTest>

#include <memory>

#include "app_identity.h"
#include "autostart.h"
#include "config.h"
#include "decorator_manager.h"
#include "decorator_picker.h"
#include "note_decorator.h"
#include "note_widgets.h"
#include "note_window.h"
#include "notes_list.h"
#include "storage.h"
#include "tray_manager.h"
#include "utils.h"
#include "version.h"
#include "widgets.h"

class TrayManagerTest : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(m_tempDir.isValid());
        qputenv("XDG_CONFIG_HOME", m_tempDir.filePath(QStringLiteral("cfg")).toUtf8());
        qputenv("XDG_DATA_HOME", m_tempDir.filePath(QStringLiteral("data")).toUtf8());
        qputenv("XDG_CACHE_HOME", m_tempDir.filePath(QStringLiteral("cache")).toUtf8());
        washi::initializeApplication(
            *qApp,
            QStringLiteral("washi"),
            QStringLiteral("washi-test-tray"),
            QStringLiteral("Washi Test"),
            QStringLiteral("washi-test-tray"));
    }

    void init() {
        m_db = std::make_shared<washi::storage::NoteDatabase>(
            m_tempDir.filePath(QStringLiteral("notes_%1.db").arg(++m_dbCounter)));
        washi::storage::setDb(m_db);
        const auto s = washi::appSettings();
        s->clear();
        s->sync();
        QFile::remove(washi::autostart::desktopPath());
        qApp->setProperty("is_quitting", false);
    }

    void cleanup() {
        QApplication::processEvents();
        washi::StickyNote::setDecoratorPickerFactory(nullptr);
        washi::storage::setDb(nullptr);
        m_db.reset();
        QFile::remove(washi::autostart::desktopPath());
    }

    void firstLaunchCreatesWelcomeNoteAndSetsFlags() {
        washi::TrayManagerOptions opts;
        opts.trayAvailableOverride = true;
        opts.xcbAvailableOverride = true;
        opts.defaultAutostartEnabled = false;

        washi::TrayManager tray(*qApp, opts);
        QApplication::processEvents();

        QVERIFY(!qApp->quitOnLastWindowClosed());
        QCOMPARE(tray.openNotes().size(), 1);
        auto *note = tray.openNotes().begin().value().data();
        QVERIFY(note != nullptr);
        QCOMPARE(note->title(), QStringLiteral("Welcome to Washi"));
        QCOMPARE(note->decoratorType(), QStringLiteral("none"));
        QVERIFY(!note->isDecorated());

        auto *created = tray.createNewNote();
        QVERIFY(created != nullptr);
        QCOMPARE(created->decoratorType(), QStringLiteral("none"));
        QVERIFY(!created->isDecorated());

        const auto s = washi::appSettings();
        QVERIFY(s->value(QStringLiteral("first_launch_completed")).toBool());
        QCOMPARE(
            s->value(QString::fromLatin1(washi::config::kSettingLastSeenVersion)).toString(),
            QLatin1String(washi::kVersion));
    }

    void subsequentAutostartWithNoNotesStaysSilent() {
        const auto s = washi::appSettings();
        s->setValue(QStringLiteral("first_launch_completed"), true);
        s->sync();

        washi::TrayManagerOptions opts;
        opts.startupAction = QStringLiteral("autostart");
        opts.trayAvailableOverride = true;
        opts.xcbAvailableOverride = true;
        opts.defaultAutostartEnabled = false;

        washi::TrayManager tray(*qApp, opts);
        QApplication::processEvents();

        QCOMPARE(tray.openNotes().size(), 0);
        QVERIFY(tray.showNoteMenu() != nullptr);
        QCOMPARE(tray.showNoteMenu()->actions().size(), 1);
        QCOMPARE(tray.showNoteMenu()->actions().first()->text(), QStringLiteral("(no saved notes)"));
        QVERIFY(!tray.showNoteMenu()->actions().first()->isEnabled());
    }

    void upgradeShowsWhatsNewNote() {
        const auto s = washi::appSettings();
        s->setValue(QStringLiteral("first_launch_completed"), true);
        s->setValue(QString::fromLatin1(washi::config::kSettingLastSeenVersion), QStringLiteral("0.9.0"));
        s->sync();

        washi::TrayManagerOptions opts;
        opts.trayAvailableOverride = true;
        opts.xcbAvailableOverride = true;
        opts.defaultAutostartEnabled = false;
        opts.whatsNewReleasesOverride = QMap<QString, washi::whats_new::Release>{
            {QLatin1String(washi::kVersion),
             {QStringLiteral("What's New in 1.0"), QStringLiteral("<p>Native C++/Qt6 rewrite</p>")}},
        };

        washi::TrayManager tray(*qApp, opts);
        QApplication::processEvents();

        QCOMPARE(tray.openNotes().size(), 1);
        QCOMPARE(tray.openNotes().begin().value()->title(), QStringLiteral("What's New in 1.0"));
        QCOMPARE(
            washi::appSettings()
                ->value(QString::fromLatin1(washi::config::kSettingLastSeenVersion))
                .toString(),
            QLatin1String(washi::kVersion));
    }

    void forceCollapseUnpinnedRulesD088() {
        const auto s = washi::appSettings();
        s->setValue(QStringLiteral("first_launch_completed"), true);
        s->setValue(QString::fromLatin1(washi::config::kSettingAutoCollapseOnBlur), true);
        s->sync();

        // Two unpinned expanded open notes -> both must restore collapsed
        for (int i = 0; i < 2; ++i) {
            washi::storage::NoteRecord rec;
            rec.id = QStringLiteral("u%1").arg(i);
            rec.title = QStringLiteral("Unpinned %1").arg(i);
            rec.content = QStringLiteral("<p>Note %1</p>").arg(i);
            rec.collapsed = false;
            rec.pinned = false;
            rec.keepOnDesktop = false;
            rec.isOpen = true;
            m_db->saveNote(rec, true);
        }

        {
            washi::TrayManagerOptions opts;
            opts.startupAction = QStringLiteral("activate");
            opts.trayAvailableOverride = true;
            opts.xcbAvailableOverride = true;
            opts.defaultAutostartEnabled = false;

            washi::TrayManager tray(*qApp, opts);
            QApplication::processEvents();
            QCOMPARE(tray.openNotes().size(), 2);
            QVERIFY(tray.openNotes().value(QStringLiteral("u0"))->isCollapsed());
            QVERIFY(tray.openNotes().value(QStringLiteral("u1"))->isCollapsed());
        }
        QApplication::processEvents();

        // Single unpinned expanded open note on autostart -> restores collapsed
        m_db->deleteNote(QStringLiteral("u1"));
        {
            washi::TrayManagerOptions opts;
            opts.startupAction = QStringLiteral("autostart");
            opts.trayAvailableOverride = true;
            opts.xcbAvailableOverride = true;
            opts.defaultAutostartEnabled = false;

            washi::TrayManager tray(*qApp, opts);
            QApplication::processEvents();
            QCOMPARE(tray.openNotes().size(), 1);
            QVERIFY(tray.openNotes().value(QStringLiteral("u0"))->isCollapsed());
        }
        QApplication::processEvents();

        // Single unpinned expanded open note on manual activate -> stays expanded
        {
            washi::TrayManagerOptions opts;
            opts.startupAction = QStringLiteral("activate");
            opts.trayAvailableOverride = true;
            opts.xcbAvailableOverride = true;
            opts.defaultAutostartEnabled = false;

            washi::TrayManager tray(*qApp, opts);
            QApplication::processEvents();
            QCOMPARE(tray.openNotes().size(), 1);
            QVERIFY(!tray.openNotes().value(QStringLiteral("u0"))->isCollapsed());
        }
    }

    void noTrayFallbackOpensNotesListAndSetsQuitOnLastClosed() {
        const auto s = washi::appSettings();
        s->setValue(QStringLiteral("first_launch_completed"), true);
        s->sync();

        washi::TrayManagerOptions opts;
        opts.startupAction = QStringLiteral("autostart");
        opts.trayAvailableOverride = false;
        opts.xcbAvailableOverride = true;
        opts.defaultAutostartEnabled = false;

        washi::TrayManager tray(*qApp, opts);
        QApplication::processEvents();

        QVERIFY(qApp->quitOnLastWindowClosed());
        QVERIFY(tray.notesListWindow() != nullptr);
        QVERIFY(tray.notesListWindow()->isVisible());
    }

    void showNoteSubmenuSyncsInPlaceAndRespectsLimit() {
        const auto s = washi::appSettings();
        s->setValue(QStringLiteral("first_launch_completed"), true);
        s->sync();

        washi::TrayManagerOptions opts;
        opts.startupAction = QStringLiteral("autostart");
        opts.trayAvailableOverride = true;
        opts.xcbAvailableOverride = true;
        opts.defaultAutostartEnabled = false;

        washi::TrayManager tray(*qApp, opts);
        QList<washi::StickyNote *> created;
        const QDateTime baseUtc = QDateTime::currentDateTimeUtc().addSecs(-600);
        const int total = washi::config::kTrayMenuNoteLimit + 2;
        for (int i = 0; i < total; ++i) {
            washi::CreateNoteOptions nopts;
            nopts.title = QStringLiteral("Note %1").arg(i, 2, 10, QLatin1Char('0'));
            nopts.content = QStringLiteral("<p>Content %1</p>").arg(i);
            nopts.lastEdited = baseUtc.addSecs(i).toString(Qt::ISODate);
            nopts.present = false;
            created.append(tray.createNewNote(nopts));
        }

        tray.syncShowNoteSubmenu();
        const QList<QAction *> actionsBefore = tray.showNoteMenu()->actions();
        QCOMPARE(actionsBefore.size(), washi::config::kTrayMenuNoteLimit + 1);
        QCOMPARE(actionsBefore.last()->text(), QStringLiteral("+2 more\u2026"));
        QVERIFY(!actionsBefore.last()->isEnabled());

        // Rename newest note (action index 0) and confirm same QAction pointer is updated in-place
        QAction *firstActionPtr = actionsBefore.first();
        washi::StickyNote *newest = created.last();
        newest->titleBar()->dragHandle()->titleWidget()->setText(QStringLiteral("Old"));
        QVERIFY(newest->titleBar()->startTitleEdit());
        auto *titleEdit = newest->titleBar()->dragHandle()->titleWidget()->editWidgetIfCreated();
        QVERIFY(titleEdit != nullptr);
        titleEdit->setText(QStringLiteral("Renamed Note"));
        newest->titleBar()->dragHandle()->titleWidget()->commitEdit();
        newest->save(true);
        const QList<QAction *> actionsAfter = tray.showNoteMenu()->actions();
        QCOMPARE(actionsAfter.first(), firstActionPtr);
        QCOMPARE(actionsAfter.first()->text(), QStringLiteral("Renamed Note"));
    }

    void instanceActionsAndSaveAllNotesOnQuit() {
        const auto s = washi::appSettings();
        s->setValue(QStringLiteral("first_launch_completed"), true);
        s->setValue(QString::fromLatin1(washi::config::kSettingAutoDeleteEmpty), true);
        s->sync();

        washi::TrayManagerOptions opts;
        opts.startupAction = QStringLiteral("autostart");
        opts.trayAvailableOverride = true;
        opts.xcbAvailableOverride = true;
        opts.defaultAutostartEnabled = false;

        washi::TrayManager tray(*qApp, opts);

        tray.handleInstanceAction(QStringLiteral("autostart"));
        QCOMPARE(tray.openNotes().size(), 0);

        tray.handleInstanceAction(QStringLiteral("new-note"));
        QCOMPARE(tray.openNotes().size(), 1);
        const QString emptyId = tray.openNotes().begin().key();

        washi::CreateNoteOptions nonEmptyOpts;
        nonEmptyOpts.title = QStringLiteral("Keep Me");
        nonEmptyOpts.content = QStringLiteral("<p>Real content</p>");
        nonEmptyOpts.present = false;
        washi::StickyNote *kept = tray.createNewNote(nonEmptyOpts);
        const QString keptId = kept->noteId();

        tray.handleInstanceAction(QStringLiteral("notes-list"));
        QVERIFY(tray.notesListWindow() != nullptr);
        QVERIFY(tray.notesListWindow()->isVisible());

        qApp->setProperty("is_quitting", true);
        tray.saveAllNotes();
        QApplication::processEvents();

        QVERIFY(!m_db->getNote(emptyId).has_value());
        const auto keptRec = m_db->getNote(keptId);
        QVERIFY(keptRec.has_value());
        QVERIFY(keptRec->isOpen);
    }

    void restoreTenNotesQuietlyUnfocused() {
        const auto s = washi::appSettings();
        s->setValue(QStringLiteral("first_launch_completed"), true);
        s->setValue(QString::fromLatin1(washi::config::kSettingAutoCollapseOnBlur), true);
        s->sync();

        for (int i = 0; i < 10; ++i) {
            washi::storage::NoteRecord rec;
            rec.id = QStringLiteral("c%1").arg(i);
            rec.title = QStringLiteral("Collapsed %1").arg(i);
            rec.content = QStringLiteral("<p>Note %1</p>").arg(i);
            rec.collapsed = false;
            rec.pinned = false;
            rec.keepOnDesktop = false;
            rec.isOpen = true;
            m_db->saveNote(rec, true);
        }

        {
            washi::TrayManagerOptions opts;
            opts.startupAction = QStringLiteral("activate");
            opts.trayAvailableOverride = true;
            opts.xcbAvailableOverride = true;
            opts.defaultAutostartEnabled = false;

            washi::TrayManager tray(*qApp, opts);
            QApplication::processEvents();
            QCOMPARE(tray.openNotes().size(), 10);
            for (const auto &notePtr : tray.openNotes()) {
                QVERIFY(notePtr != nullptr);
                QVERIFY(notePtr->isCollapsed());
                QVERIFY(!notePtr->isFocused());
            }
        }
        QApplication::processEvents();

        m_db = std::make_shared<washi::storage::NoteDatabase>(
            m_tempDir.filePath(QStringLiteral("notes_%1.db").arg(++m_dbCounter)));
        washi::storage::setDb(m_db);

        for (int i = 0; i < 10; ++i) {
            washi::storage::NoteRecord rec;
            rec.id = QStringLiteral("d%1").arg(i);
            rec.title = QStringLiteral("Desktop %1").arg(i);
            rec.content = QStringLiteral("<p>Desktop note %1</p>").arg(i);
            rec.collapsed = false;
            rec.pinned = false;
            rec.keepOnDesktop = true;
            rec.isOpen = true;
            m_db->saveNote(rec, true);
        }

        {
            washi::TrayManagerOptions opts;
            opts.startupAction = QStringLiteral("activate");
            opts.trayAvailableOverride = true;
            opts.xcbAvailableOverride = true;
            opts.defaultAutostartEnabled = false;

            washi::TrayManager tray(*qApp, opts);
            QApplication::processEvents();
            QCOMPARE(tray.openNotes().size(), 10);
            for (const auto &notePtr : tray.openNotes()) {
                QVERIFY(notePtr != nullptr);
                QVERIFY(!notePtr->isCollapsed());
                QVERIFY(notePtr->isKeepOnDesktop());
                QVERIFY(!notePtr->isFocused());
            }
        }
    }

    void deletingCustomStickerUpdatesAllOpenAndClosedNotesAndSelfHealsMissing() {
        const auto s = washi::appSettings();
        s->setValue(QStringLiteral("first_launch_completed"), true);
        s->setValue(QString::fromLatin1(washi::config::kSettingAutoCollapseOnBlur), false);
        s->sync();

        QImage img(64, 64, QImage::Format_ARGB32);
        img.fill(Qt::darkGreen);
        const QString srcPath = m_tempDir.filePath(QStringLiteral("shared_sticker.png"));
        QVERIFY(img.save(srcPath));
        const std::optional<QString> customId =
            washi::decorators::importCustomDecorator(srcPath);
        QVERIFY(customId.has_value());
        const QString storedPath = washi::decorators::getDecoratorImagePath(*customId);
        QVERIFY(!storedPath.isEmpty());

        auto saveDecorated = [&](const QString &id, const QString &decId, bool open) {
            washi::storage::NoteRecord rec;
            rec.id = id;
            rec.title = id;
            rec.content = QStringLiteral("<p>Body %1</p>").arg(id);
            rec.collapsed = false;
            rec.keepOnDesktop = true;
            rec.decorated = decId;
            rec.decoratorFlipH = true;
            rec.isOpen = open;
            m_db->saveNote(rec, open);
        };

        saveDecorated(QStringLiteral("open-a"), *customId, true);
        saveDecorated(QStringLiteral("open-b"), *customId, true);
        saveDecorated(QStringLiteral("closed-c"), *customId, false);
        saveDecorated(QStringLiteral("missing-d"), QStringLiteral("custom:deleted_before_launch.png"), true);

        washi::TrayManagerOptions opts;
        opts.startupAction = QStringLiteral("activate");
        opts.trayAvailableOverride = true;
        opts.xcbAvailableOverride = true;
        opts.defaultAutostartEnabled = false;

        washi::TrayManager tray(*qApp, opts);
        QApplication::processEvents();

        washi::StickyNote *noteA = tray.openNotes().value(QStringLiteral("open-a")).data();
        washi::StickyNote *noteB = tray.openNotes().value(QStringLiteral("open-b")).data();
        washi::StickyNote *noteMissing = tray.openNotes().value(QStringLiteral("missing-d")).data();
        QVERIFY(noteA != nullptr);
        QVERIFY(noteB != nullptr);
        QVERIFY(noteMissing != nullptr);

        QCOMPARE(noteA->decoratorType(), *customId);
        QCOMPARE(noteB->decoratorType(), *customId);
        QVERIFY(noteB->isDecorated());
        QVERIFY(noteB->decorator() != nullptr);
        QVERIFY(noteB->decorator()->hasImage());

        // Missing custom sticker self-heals to "none" on load.
        QCOMPARE(noteMissing->decoratorType(), QStringLiteral("none"));
        QVERIFY(!noteMissing->isDecorated());
        QVERIFY(noteMissing->decorator() != nullptr);
        QVERIFY(!noteMissing->decorator()->hasImage());

        // Open Note A's decorator picker through TrayManager's factory and delete the sticker.
        QVERIFY(QMetaObject::invokeMethod(noteA, "showDecoratorPicker"));
        QApplication::processEvents();

        washi::DecoratorPickerDialog *picker = nullptr;
        for (QWidget *tl : QApplication::topLevelWidgets()) {
            if (auto *p = qobject_cast<washi::DecoratorPickerDialog *>(tl)) {
                picker = p;
                break;
            }
        }
        QVERIFY(picker != nullptr);
        const QColor expectedNoteBg(washi::utils::getTheme(noteA->themeName()).bg);
        QCOMPARE(picker->previewBgColor(), expectedNoteBg);
        QVERIFY(!picker->thumbnailCards().isEmpty());
        QCOMPARE(picker->thumbnailCards().first()->previewBgColor(), expectedNoteBg);

        QString seenId;
        int seenCount = -1;
        picker->setDeleteConfirmCallback([&](const QString &id, int count) {
            seenId = id;
            seenCount = count;
            return true;
        });

        picker->deleteCustomById(*customId);
        QApplication::processEvents();

        QCOMPARE(seenId, *customId);
        QCOMPARE(seenCount, 3);
        QVERIFY(washi::decorators::getDecoratorImagePath(*customId).isEmpty());
        QVERIFY(washi::NoteDecorator::cachedSourceImage(storedPath).isNull());

        QCOMPARE(noteA->decoratorType(), QStringLiteral("none"));
        QVERIFY(!noteA->isDecorated());
        QVERIFY(!noteA->decorator()->hasImage());

        QCOMPARE(noteB->decoratorType(), QStringLiteral("none"));
        QVERIFY(!noteB->isDecorated());
        QVERIFY(!noteB->decorator()->isVisible());
        QVERIFY(!noteB->decorator()->hasImage());
        QVERIFY(!noteB->decoratorFlipH());

        const auto closedRec = m_db->getNote(QStringLiteral("closed-c"));
        QVERIFY(closedRec.has_value());
        QCOMPARE(closedRec->decorated, QStringLiteral("none"));
        QVERIFY(!closedRec->decoratorFlipH);

        picker->close();
        QApplication::processEvents();
    }

    void trayMenuActionsUseSymbolicThemeNamesWithTablerFallback() {
        const auto s = washi::appSettings();
        s->setValue(QStringLiteral("first_launch_completed"), true);
        s->sync();

        washi::TrayManagerOptions opts;
        opts.startupAction = QStringLiteral("autostart");
        opts.trayAvailableOverride = true;
        opts.xcbAvailableOverride = true;
        opts.defaultAutostartEnabled = false;

        washi::TrayManager tray(*qApp, opts);
        washi::CreateNoteOptions nopts;
        nopts.title = QStringLiteral("Menu Test Note");
        nopts.content = QStringLiteral("<p>Body</p>");
        nopts.present = false;
        tray.createNewNote(nopts);
        tray.syncShowNoteSubmenu();

        QVERIFY(tray.trayMenu() != nullptr);
        const QStringList expectedThemeNames = {
            QStringLiteral("list-add-symbolic"),
            QStringLiteral("format-justify-left-symbolic"),
            QStringLiteral("view-fullscreen-symbolic"),
            QStringLiteral("document-edit-symbolic"),
            QStringLiteral("preferences-system-symbolic"),
            QStringLiteral("input-keyboard-symbolic"),
            QStringLiteral("help-about-symbolic"),
            QStringLiteral("window-close-symbolic"),
        };
        QStringList actualThemeNames;
        for (QAction *act : tray.trayMenu()->actions()) {
            if (!act || act->isSeparator()) {
                continue;
            }
            const QIcon ic = act->icon();
            QVERIFY2(!ic.isNull(), qPrintable(act->text()));
            QVERIFY2(!ic.pixmap(QSize(18, 18), 1.0).isNull(), qPrintable(act->text()));
            actualThemeNames.append(ic.name());
        }
        QCOMPARE(actualThemeNames, expectedThemeNames);

        QVERIFY(tray.showNoteMenu() != nullptr);
        QCOMPARE(tray.showNoteMenu()->actions().size(), 1);
        const QIcon subIcon = tray.showNoteMenu()->actions().first()->icon();
        QCOMPARE(subIcon.name(), QStringLiteral("document-edit-symbolic"));
        QVERIFY(!subIcon.pixmap(QSize(18, 18), 1.0).isNull());
    }

    void notesListWindowDeletesOnCloseAndReopensCleanly() {
        const auto s = washi::appSettings();
        s->setValue(QStringLiteral("first_launch_completed"), true);
        s->sync();

        washi::TrayManagerOptions opts;
        opts.startupAction = QStringLiteral("autostart");
        opts.trayAvailableOverride = true;
        opts.xcbAvailableOverride = true;
        opts.defaultAutostartEnabled = false;

        washi::TrayManager tray(*qApp, opts);
        tray.showNotesList();
        QApplication::processEvents();

        QPointer<washi::NotesListWindow> listPtr(tray.notesListWindow());
        QVERIFY(!listPtr.isNull());
        QVERIFY(listPtr->testAttribute(Qt::WA_DeleteOnClose));
        QVERIFY(listPtr->isVisible());

        listPtr->close();
        QApplication::processEvents();
        QVERIFY(listPtr.isNull());
        QVERIFY(tray.notesListWindow() == nullptr);

        tray.showNotesList();
        QApplication::processEvents();
        QVERIFY(tray.notesListWindow() != nullptr);
        QVERIFY(tray.notesListWindow()->isVisible());
    }

    void autostartWaitsForDelayedSniTrayAndAdoptsWithoutNotesListFallback() {
        const auto s = washi::appSettings();
        s->setValue(QStringLiteral("first_launch_completed"), true);
        s->setValue(QString::fromLatin1(washi::config::kSettingHideFromDock), true);
        s->sync();

        washi::storage::NoteRecord rec;
        rec.id = QStringLiteral("delayed-sni-1");
        rec.title = QStringLiteral("Delayed SNI Note");
        rec.content = QStringLiteral("<p>Hello</p>");
        rec.collapsed = false;
        rec.keepOnDesktop = true;
        rec.isOpen = true;
        m_db->saveNote(rec, true);

        washi::SystemTrayProbeState probeState = washi::SystemTrayProbeState::Unavailable;
        washi::TrayManagerOptions opts;
        opts.startupAction = QStringLiteral("autostart");
        opts.xcbAvailableOverride = true;
        opts.defaultAutostartEnabled = false;
        opts.trayProbeOverride = [&probeState]() { return probeState; };
        opts.autostartTrayWaitTimeoutMs = 500;
        opts.autostartTrayPollIntervalMs = 20;

        washi::TrayManager tray(*qApp, opts);
        QApplication::processEvents();

        QVERIFY(!tray.isTrayAvailable());
        QVERIFY(tray.isWaitingForAutostartTray());
        QVERIFY(!qApp->quitOnLastWindowClosed());
        QVERIFY(tray.notesListWindow() == nullptr);
        QVERIFY(tray.trayIcon() == nullptr);
        QCOMPARE(tray.openNotes().size(), 1);

        probeState = washi::SystemTrayProbeState::SniReady;
        QTRY_VERIFY_WITH_TIMEOUT(tray.isTrayAvailable(), 500);

        QVERIFY(!tray.isWaitingForAutostartTray());
        QVERIFY(tray.trayIcon() != nullptr);
        QVERIFY(tray.trayMenu() != nullptr);
        QVERIFY(tray.showNoteMenu() != nullptr);
        QCOMPARE(tray.showNoteMenu()->actions().size(), 1);
        QVERIFY(tray.notesListWindow() == nullptr);
        QVERIFY(!qApp->quitOnLastWindowClosed());
    }

    void autostartFallsBackToNotesListAfterTrayTimeoutAndCanStillAdoptLateTray() {
        const auto s = washi::appSettings();
        s->setValue(QStringLiteral("first_launch_completed"), true);
        s->sync();

        washi::SystemTrayProbeState probeState = washi::SystemTrayProbeState::Unavailable;
        washi::TrayManagerOptions opts;
        opts.startupAction = QStringLiteral("autostart");
        opts.xcbAvailableOverride = true;
        opts.defaultAutostartEnabled = false;
        opts.trayProbeOverride = [&probeState]() { return probeState; };
        opts.autostartTrayWaitTimeoutMs = 80;
        opts.autostartTrayPollIntervalMs = 20;

        washi::TrayManager tray(*qApp, opts);
        QApplication::processEvents();

        QVERIFY(tray.isWaitingForAutostartTray());
        QVERIFY(tray.notesListWindow() == nullptr);

        QTRY_VERIFY_WITH_TIMEOUT(!tray.isWaitingForAutostartTray(), 500);
        QVERIFY(!tray.isTrayAvailable());
        QVERIFY(qApp->quitOnLastWindowClosed());
        QVERIFY(tray.notesListWindow() != nullptr);
        QVERIFY(tray.notesListWindow()->isVisible());

        probeState = washi::SystemTrayProbeState::SniReady;
        tray.recheckSystemTrayAvailability();
        QApplication::processEvents();

        QVERIFY(tray.isTrayAvailable());
        QVERIFY(!qApp->quitOnLastWindowClosed());
        QVERIFY(tray.trayIcon() != nullptr);
        QVERIFY(tray.trayMenu() != nullptr);
    }

    void autostartDefersXEmbedBrieflyToPreferSniAndManualXEmbedIsImmediate() {
        const auto s = washi::appSettings();
        s->setValue(QStringLiteral("first_launch_completed"), true);
        s->sync();

        {
            washi::TrayManagerOptions opts;
            opts.startupAction = QStringLiteral("autostart");
            opts.xcbAvailableOverride = true;
            opts.defaultAutostartEnabled = false;
            opts.trayProbeOverride = []() { return washi::SystemTrayProbeState::XEmbedReady; };
            opts.autostartTrayWaitTimeoutMs = 400;
            opts.autostartTrayPollIntervalMs = 20;
            opts.autostartXEmbedDeferMs = 60;

            washi::TrayManager tray(*qApp, opts);
            QApplication::processEvents();

            QVERIFY(!tray.isTrayAvailable());
            QVERIFY(tray.isWaitingForAutostartTray());
            QVERIFY(tray.notesListWindow() == nullptr);

            QTRY_VERIFY_WITH_TIMEOUT(tray.isTrayAvailable(), 500);
            QVERIFY(!tray.isWaitingForAutostartTray());
            QVERIFY(tray.trayIcon() != nullptr);
            QVERIFY(tray.trayMenu() != nullptr);
        }
        QApplication::processEvents();

        {
            washi::TrayManagerOptions opts;
            opts.startupAction = QStringLiteral("activate");
            opts.xcbAvailableOverride = true;
            opts.defaultAutostartEnabled = false;
            opts.trayProbeOverride = []() { return washi::SystemTrayProbeState::XEmbedReady; };

            washi::TrayManager tray(*qApp, opts);
            QApplication::processEvents();

            QVERIFY(tray.isTrayAvailable());
            QVERIFY(!tray.isWaitingForAutostartTray());
            QVERIFY(tray.trayIcon() != nullptr);
            QVERIFY(!qApp->quitOnLastWindowClosed());
        }
    }

private:
    QTemporaryDir m_tempDir;
    std::shared_ptr<washi::storage::NoteDatabase> m_db;
    int m_dbCounter = 0;
};

QTEST_MAIN(TrayManagerTest)
#include "test_tray_manager.moc"
