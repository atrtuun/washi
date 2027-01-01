#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

#include "app_identity.h"
#include "autostart.h"

class AutostartTest : public QObject {
    Q_OBJECT

private slots:
    void channelDetectionAndQuoting() {
        qunsetenv("SNAP_NAME");
        qunsetenv("FLATPAK_ID");
        QCOMPARE(washi::autostart::isSnapRuntime(), false);
        QCOMPARE(washi::autostart::runtimeChannel(), QStringLiteral("native"));

        qputenv("SNAP_NAME", "other-snap");
        QCOMPARE(washi::autostart::isSnapRuntime(), false);
        qputenv("SNAP_NAME", "washi");
        QCOMPARE(washi::autostart::isSnapRuntime(), true);
        QCOMPARE(washi::autostart::runtimeChannel(), QStringLiteral("snap"));
        qunsetenv("SNAP_NAME");

        QCOMPARE(washi::autostart::shSingleQuote(QStringLiteral("a'b")), QStringLiteral("'a'\\''b'"));
        QCOMPARE(washi::autostart::xdgQuote(QStringLiteral("a\"$b\\c`d")),
                 QStringLiteral("\"a\\\"\\$b\\\\c\\`d\""));
    }

    void enableDisableDesktopEntryAndSkipUnchanged() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        qputenv("XDG_CONFIG_HOME", tmp.path().toUtf8());
        qunsetenv("SNAP_NAME");
        qunsetenv("FLATPAK_ID");

        washi::initializeApplication(
            *qGuiApp,
            QStringLiteral("washi"),
            QStringLiteral("washi-autostart-test"),
            QStringLiteral("Washi Test"),
            QStringLiteral("washi-autostart-test"));

        const QString dummyExe = QDir(tmp.path()).filePath(QStringLiteral("washi-bin"));
        QFile exeFile(dummyExe);
        QVERIFY(exeFile.open(QIODevice::WriteOnly));
        exeFile.write("#!/bin/sh\n");
        exeFile.close();
        QVERIFY(exeFile.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                                       QFileDevice::ExeOwner));

        QVERIFY(!washi::autostart::isEnabled());
        washi::autostart::setEnabled(true, dummyExe);
        QVERIFY(washi::autostart::isEnabled());

        QFile desktopFile(washi::autostart::desktopPath());
        QVERIFY(desktopFile.open(QIODevice::ReadOnly | QIODevice::Text));
        const QString content = QString::fromUtf8(desktopFile.readAll());
        QVERIFY(content.contains(QStringLiteral("Name=Washi Test")));
        QVERIFY(content.contains(QStringLiteral("--autostart")));
        QVERIFY(content.contains(QStringLiteral("X-GNOME-Autostart-enabled=true")));
        QVERIFY(content.contains(QStringLiteral("X-LXQt-Need-Tray=true")));
        desktopFile.close();

        // Calling again should be idempotent
        washi::autostart::setEnabled(true, dummyExe);
        QVERIFY(washi::autostart::isEnabled());

        // Existing entries missing X-LXQt-Need-Tray=true are migrated in-place
        QVERIFY(desktopFile.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text));
        desktopFile.write(
            "[Desktop Entry]\n"
            "Type=Application\n"
            "Name=Washi Test\n"
            "Exec=/usr/bin/washi --autostart\n"
            "X-GNOME-Autostart-enabled=true\n"
            "Terminal=false\n"
            "Categories=Utility;\n");
        desktopFile.close();

        washi::autostart::setEnabled(true, dummyExe);
        QVERIFY(desktopFile.open(QIODevice::ReadOnly | QIODevice::Text));
        const QString migrated = QString::fromUtf8(desktopFile.readAll());
        QVERIFY(migrated.contains(QStringLiteral("X-LXQt-Need-Tray=true")));
        desktopFile.close();

        washi::autostart::setEnabled(false, dummyExe);
        QVERIFY(!washi::autostart::isEnabled());
    }
};

QTEST_MAIN(AutostartTest)
#include "test_autostart.moc"
