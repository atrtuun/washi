#include <QDir>
#include <QTemporaryDir>
#include <QtTest>

#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include "single_instance.h"

namespace si = washi::single_instance;

class SingleInstanceTest : public QObject {
    Q_OBJECT

private slots:
    void sha256MatchesKnownVectors() {
        QCOMPARE(
            QString::fromStdString(si::sha256Hex("")),
            QStringLiteral("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"));
        QCOMPARE(
            QString::fromStdString(si::sha256Hex("abc")),
            QStringLiteral("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
        QCOMPARE(
            QString::fromStdString(si::sha256Hex("native:io.github.atrtuun.washi:washi::0")),
            QStringLiteral("4759d4a22fbad8f9d301b6ded4cd4525a4be9f9d2860b5bc57126b9da33b551f"));
    }

    void actionFromArgvAndInstanceKey() {
        const char *argv1[] = {"washi"};
        QCOMPARE(QString::fromStdString(si::actionFromArgv(1, argv1)), QStringLiteral("activate"));

        const char *argv2[] = {"washi", "--notes-list"};
        QCOMPARE(QString::fromStdString(si::actionFromArgv(2, argv2)), QStringLiteral("notes-list"));

        const char *argv3[] = {"washi", "--new-note", "--autostart"};
        QCOMPARE(QString::fromStdString(si::actionFromArgv(3, argv3)), QStringLiteral("new-note"));

        const char *argv4[] = {"washi", "--autostart"};
        QCOMPARE(QString::fromStdString(si::actionFromArgv(2, argv4)), QStringLiteral("autostart"));

        qputenv("DISPLAY", ":99");
        QCOMPARE(
            QString::fromStdString(si::instanceKey("native", "io.github.atrtuun.washi", "washi")),
            QStringLiteral("native:io.github.atrtuun.washi:washi::99"));
    }

    void lockOwnershipHandoffAndTakeover() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        qputenv("XDG_RUNTIME_DIR", tmp.path().toUtf8());
        qputenv("DISPLAY", ":77");

        const std::string key = si::instanceKey("native", "washi-test", "washi-test");
        si::InstanceClaim primary = si::claimSingleInstance(key, si::kActivate);
        QVERIFY(primary.isPrimary());
        QVERIFY(primary.guardAvailable());
        QVERIFY(primary.listenerFd() >= 0);
        QVERIFY(primary.lockFd() >= 0);

        // Second launch hands off action and exits non-primary
        si::InstanceClaim secondary = si::claimSingleInstance(key, si::kNewNote);
        QVERIFY(!secondary.isPrimary());
        QVERIFY(secondary.delivered());

        struct pollfd pfd {primary.listenerFd(), POLLIN, 0};
        QCOMPARE(::poll(&pfd, 1, 500), 1);
        const int clientFd = ::accept(primary.listenerFd(), nullptr, nullptr);
        QVERIFY(clientFd >= 0);
        char buf[64] {};
        const ssize_t n = ::read(clientFd, buf, sizeof(buf) - 1);
        ::close(clientFd);
        QVERIFY(n > 0);
        QCOMPARE(QString::fromUtf8(buf, static_cast<int>(n)).trimmed(), QStringLiteral("new-note"));

        // stopListening removes socket but keeps lock
        primary.stopListening();
        QVERIFY(primary.listenerFd() < 0);
        QVERIFY(primary.lockFd() >= 0);
        QVERIFY(!QFile::exists(QString::fromStdString(primary.socketPath())));

        // Once lock releases, next claim becomes primary cleanly
        primary.releaseLock();
        si::InstanceClaim successor = si::claimSingleInstance(key, si::kNotesList);
        QVERIFY(successor.isPrimary());
        successor.close(true);
    }

    void rejectsSymlinkFallbackDir() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        qunsetenv("XDG_RUNTIME_DIR");
        qputenv("TMPDIR", tmp.path().toUtf8());

        const QString target = QDir(tmp.path()).filePath(QStringLiteral("real"));
        QVERIFY(QDir().mkpath(target));
        const QString linkPath = QDir(tmp.path()).filePath(
            QStringLiteral("washi-%1").arg(::getuid()));
        QVERIFY(::symlink(target.toUtf8().constData(), linkPath.toUtf8().constData()) == 0);

        si::InstanceClaim claim = si::claimSingleInstance("k", si::kActivate);
        QVERIFY(claim.isPrimary());
        QVERIFY(!claim.guardAvailable());
    }
};

QTEST_MAIN(SingleInstanceTest)
#include "test_single_instance.moc"
