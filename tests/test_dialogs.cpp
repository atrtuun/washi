#include <QApplication>
#include <QTemporaryDir>
#include <QWheelEvent>
#include <QtTest>

#include "app_identity.h"
#include "config.h"
#include "dialogs.h"
#include "version.h"

class DialogsTest : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(m_tempDir.isValid());
        qputenv("XDG_CONFIG_HOME", m_tempDir.filePath(QStringLiteral("cfg")).toUtf8());
        qputenv("XDG_DATA_HOME", m_tempDir.filePath(QStringLiteral("data")).toUtf8());
        washi::initializeApplication(
            *qApp,
            QStringLiteral("washi"),
            QStringLiteral("washi-test-dialogs"),
            QStringLiteral("Washi Test"),
            QStringLiteral("washi-test-dialogs"));
    }

    void init() {
        const auto s = washi::appSettings();
        s->clear();
        s->sync();
    }

    void prefsCheckBoxTogglesOnIndicatorClick() {
        washi::PrefsCheckBox cb(QStringLiteral("Enable option"), nullptr, true);
        cb.resize(260, washi::PrefsCheckBox::kRowHeight);
        cb.show();
        QApplication::processEvents();
        QVERIFY(!cb.isChecked());

        QTest::mouseClick(&cb, Qt::LeftButton, Qt::NoModifier, cb.indicatorRect().center().toPoint());
        QVERIFY(cb.isChecked());
        cb.close();
    }

    void noteSizeCounterStepsClampsAndEmits() {
        washi::NoteSizeCounter counter(8, 24, 12);
        counter.show();
        QApplication::processEvents();

        QSignalSpy spy(&counter, &washi::NoteSizeCounter::valueChanged);
        counter.incrementButton()->click();
        QCOMPARE(counter.value(), 13);
        QCOMPARE(counter.valueLabel()->text(), QStringLiteral("13 pt"));
        QCOMPARE(spy.count(), 1);
        QCOMPARE(spy.takeFirst().at(0).toInt(), 13);

        QTest::keyClick(&counter, Qt::Key_PageUp);
        QCOMPARE(counter.value(), 15);
        QTest::keyClick(&counter, Qt::Key_End);
        QCOMPARE(counter.value(), 24);
        QVERIFY(!counter.incrementButton()->isEnabled());
        counter.incrementButton()->click();
        QCOMPARE(counter.value(), 24);

        QTest::keyClick(&counter, Qt::Key_Home);
        QCOMPARE(counter.value(), 8);
        QVERIFY(!counter.decrementButton()->isEnabled());
        counter.setValue(99);
        QCOMPARE(counter.value(), 24);
        counter.close();
    }

    void preferencesWindowSwitchesPagesAndShowsShortcutsAbout() {
        washi::PreferencesWindow win(true, true);
        QCOMPARE(win.currentPage(), QStringLiteral("settings"));
        QCOMPARE(win.windowTitle(), QStringLiteral("Settings"));

        win.showPage(QStringLiteral("shortcuts"));
        QCOMPARE(win.currentPage(), QStringLiteral("shortcuts"));
        QCOMPARE(win.windowTitle(), QStringLiteral("Keyboard Shortcuts"));
        QVERIFY(!win.shortcutsPage()->keycapLabels().isEmpty());

        win.showPage(QStringLiteral("about"));
        QCOMPARE(win.currentPage(), QStringLiteral("about"));
        QCOMPARE(win.windowTitle(), QStringLiteral("About"));
        QVERIFY(win.aboutPage()->versionLabel()->text().contains(QLatin1String(washi::kVersion)));
        QCOMPARE(win.aboutPage()->builtWithLabel()->text(), QStringLiteral("Built with C++ and Qt 6"));
        QVERIFY(win.aboutPage()->contactLink() != nullptr);
    }

    void settingsPagePersistsAndPreservesDisabledPreferences() {
        {
            washi::SettingsPage page(true, true);
            QSignalSpy dockSpy(&page, &washi::SettingsPage::hideFromDockChanged);
            QSignalSpy collapseSpy(&page, &washi::SettingsPage::autoCollapseChanged);
            QSignalSpy fontSpy(&page, &washi::SettingsPage::noteFontSizeChanged);

            QVERIFY(page.hideDockCheckBox()->isEnabled());
            QVERIFY(page.autoCollapseCheckBox()->isEnabled());

            page.hideDockCheckBox()->setChecked(true);
            QCOMPARE(dockSpy.count(), 1);
            QVERIFY(washi::appSettings()
                        ->value(QString::fromLatin1(washi::config::kSettingHideFromDock))
                        .toBool());

            page.autoCollapseCheckBox()->setChecked(false);
            QCOMPARE(collapseSpy.count(), 1);
            QVERIFY(!washi::appSettings()
                         ->value(QString::fromLatin1(washi::config::kSettingAutoCollapseOnBlur))
                         .toBool());

            page.autoDeleteEmptyCheckBox()->setChecked(false);
            QVERIFY(!washi::appSettings()
                         ->value(QString::fromLatin1(washi::config::kSettingAutoDeleteEmpty))
                         .toBool());

            page.noteSizeCounter()->setValue(18);
            QCOMPARE(fontSpy.count(), 1);
            QCOMPARE(
                washi::appSettings()
                    ->value(QString::fromLatin1(washi::config::kSettingNoteFontSize))
                    .toInt(),
                18);
        }

        // Pre-populate true preferences and verify disabled states do NOT erase stored settings
        const auto s = washi::appSettings();
        s->setValue(QString::fromLatin1(washi::config::kSettingHideFromDock), true);
        s->setValue(QString::fromLatin1(washi::config::kSettingAutoCollapseOnBlur), true);
        s->sync();

        washi::SettingsPage unavailablePage(false, false);
        QVERIFY(!unavailablePage.hideDockCheckBox()->isEnabled());
        QVERIFY(!unavailablePage.hideDockCheckBox()->isChecked());
        QVERIFY(!unavailablePage.autoCollapseCheckBox()->isEnabled());
        QVERIFY(!unavailablePage.autoCollapseCheckBox()->isChecked());

        QVERIFY(washi::appSettings()
                    ->value(QString::fromLatin1(washi::config::kSettingHideFromDock))
                    .toBool());
        QVERIFY(washi::appSettings()
                    ->value(QString::fromLatin1(washi::config::kSettingAutoCollapseOnBlur))
                    .toBool());
    }

private:
    QTemporaryDir m_tempDir;
};

QTEST_MAIN(DialogsTest)
#include "test_dialogs.moc"
