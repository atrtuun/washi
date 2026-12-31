#include <QAction>
#include <QApplication>
#include <QDBusMetaType>
#include <QDir>
#include <QFile>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPushButton>
#include <QTemporaryDir>
#include <QtTest>

#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include "focus_ring.h"
#include "instance_server.h"
#include "single_instance.h"
#include "sni_suppressor.h"
#include "widgets.h"

class ChromeWidgetsTest : public QObject {
    Q_OBJECT

private slots:
    void focusRingTracksTabVsMouse() {
        washi::focus_ring::install(*qApp);
        QWidget host;
        auto *first = new QPushButton(QStringLiteral("First"), &host);
        auto *btn = new QPushButton(QStringLiteral("Ok"), &host);
        host.show();
        host.activateWindow();
        QApplication::processEvents();
        first->setFocus(Qt::OtherFocusReason);
        QApplication::processEvents();
        btn->clearFocus();
        btn->setFocus(Qt::TabFocusReason);
        QApplication::processEvents();
        QVERIFY(washi::focus_ring::keyboardNavigationActive());
        QVERIFY(washi::focus_ring::isFocusVisible(btn));

        QMouseEvent press(
            QEvent::MouseButtonPress,
            QPointF(2, 2),
            QPointF(2, 2),
            Qt::LeftButton,
            Qt::LeftButton,
            Qt::NoModifier);
        QCoreApplication::sendEvent(btn, &press);
        QVERIFY(!washi::focus_ring::keyboardNavigationActive());
        QVERIFY(!washi::focus_ring::isFocusVisible(btn));

        QKeyEvent tab(QEvent::KeyPress, Qt::Key_Tab, Qt::NoModifier);
        QCoreApplication::sendEvent(btn, &tab);
        QVERIFY(washi::focus_ring::keyboardNavigationActive());
    }

    void floatingButtonAndWashiMenuAndCornerHint() {
        washi::widgets::FloatingButton closeBtn(
            QString(),
            washi::widgets::FloatingButton::Tone::Close,
            false,
            true,
            {},
            QStringLiteral("Close"),
            QStringLiteral("Ctrl+W"));
        QCOMPARE(closeBtn.size(), QSize(28, 28));
        QCOMPARE(closeBtn.toolTip(), QStringLiteral("Close (Ctrl+W)"));
        closeBtn.clearHover();

        washi::widgets::WashiMenu menu;
        QAction *checkAct = menu.addAction(QStringLiteral("Always on top"));
        checkAct->setCheckable(true);
        checkAct->setChecked(true);
        QAction *dangerAct = menu.addAction(QStringLiteral("Delete"));
        dangerAct->setProperty("washiDestructive", true);
        washi::widgets::WashiMenu *sub = menu.addWashiMenu(QStringLiteral("More"));
        sub->addAction(QStringLiteral("Item"));
        menu.ensurePolished();
        QVERIFY(menu.sizeHint().width() > 60);
        menu.grab();

        washi::widgets::ResizeCornerHint hint;
        QCOMPARE(hint.effectiveOpacity(), 0.0);
        hint.setFocused(true);
        QCOMPARE(hint.effectiveOpacity(), washi::widgets::kResizeCornerFocusedOpacity);
        hint.setHovered(true);
        QCOMPARE(hint.effectiveOpacity(), washi::widgets::kResizeCornerHoverOpacity);

        QLineEdit lineEdit;
        washi::widgets::installLineEditContextMenu(&lineEdit);
        QVERIFY(lineEdit.property("_washi_menu_filter_installed").toBool());
    }

    void instanceServerReceivesAndDrainsOnStop() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        qputenv("XDG_RUNTIME_DIR", tmp.path().toUtf8());
        qputenv("DISPLAY", ":88");

        const std::string key =
            washi::single_instance::instanceKey("native", "washi-srv-test", "washi-srv-test");
        auto claim = washi::single_instance::claimSingleInstance(key, washi::single_instance::kActivate);
        QVERIFY(claim.isPrimary());
        const std::string sockPath = claim.socketPath();

        washi::InstanceServer server(std::move(claim));
        QStringList received;
        connect(&server, &washi::InstanceServer::actionReceived, this, [&](const QString &act) {
            received.append(act);
        });

        // Send two queued actions before processing
        for (const char *msg : {"new-note\n", "notes-list\n"}) {
            const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
            QVERIFY(fd >= 0);
            struct sockaddr_un addr {};
            addr.sun_family = AF_UNIX;
            std::memcpy(addr.sun_path, sockPath.data(), sockPath.size() + 1);
            QCOMPARE(::connect(fd, reinterpret_cast<const sockaddr *>(&addr), sizeof(addr)), 0);
            QVERIFY(::send(fd, msg, std::strlen(msg), 0) > 0);
            ::close(fd);
        }

        // stopListening unlinks socket, drains queued actions, and keeps lock
        server.stopListening();
        QCOMPARE(received, QStringList({QStringLiteral("new-note"), QStringLiteral("notes-list")}));
        QVERIFY(!QFile::exists(QString::fromStdString(sockPath)));
        QVERIFY(server.claim().lockFd() >= 0);
        server.close();
    }

    void sniSuppressorExposesMenuOnlyProperties() {
        QObject host;
        washi::sni::StatusNotifierItemActivationSuppressor adaptor(&host, nullptr);
        QCOMPARE(adaptor.itemIsMenu(), true);
        QCOMPARE(adaptor.iconName(), QStringLiteral("io.github.atrtuun.washi-symbolic"));
        QCOMPARE(
            QDBusMetaType::typeToSignature(QMetaType::fromType<washi::sni::SniPixmapList>()),
            QByteArray("a(iiay)"));

        const washi::sni::SniPixmapList pixmaps = adaptor.iconPixmap();
        QCOMPARE(pixmaps.size(), 3);
        const int expectedSizes[3] = {22, 32, 48};
        for (int i = 0; i < 3; ++i) {
            QCOMPARE(pixmaps.at(i).width, expectedSizes[i]);
            QCOMPARE(pixmaps.at(i).height, expectedSizes[i]);
            QCOMPARE(
                pixmaps.at(i).data.size(),
                pixmaps.at(i).width * pixmaps.at(i).height * 4);
        }

        // Verify big-endian ARGB32 [A, R, G, B] contains colorful pixels from app_icon.png
        bool hasColorfulArgb = false;
        const QByteArray &firstBytes = pixmaps.first().data;
        for (qsizetype off = 0; off + 3 < firstBytes.size(); off += 4) {
            const auto a = static_cast<unsigned char>(firstBytes.at(off));
            const auto r = static_cast<unsigned char>(firstBytes.at(off + 1));
            const auto b = static_cast<unsigned char>(firstBytes.at(off + 3));
            if (a > 200 && std::abs(static_cast<int>(r) - static_cast<int>(b)) > 60) {
                hasColorfulArgb = true;
                break;
            }
        }
        QVERIFY(hasColorfulArgb);

        // IconThemePath returns empty for Flatpak or when host hicolor already provides the SVG,
        // and returns the bundled assets directory otherwise.
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString fakePrefix = QDir(tmp.path()).filePath(QStringLiteral("prefix"));
        const QString binDir = QDir(fakePrefix).filePath(QStringLiteral("bin"));
        const QString bundledAssets = QDir(fakePrefix).filePath(QStringLiteral("share/washi/assets"));
        const QString emptyXdg = QDir(tmp.path()).filePath(QStringLiteral("empty_xdg"));
        const QString populatedXdg = QDir(tmp.path()).filePath(QStringLiteral("host_xdg"));
        const QString hostApps =
            QDir(populatedXdg).filePath(QStringLiteral("icons/hicolor/scalable/apps"));
        QVERIFY(QDir().mkpath(binDir));
        QVERIFY(QDir().mkpath(bundledAssets));
        QVERIFY(QDir().mkpath(emptyXdg));
        QVERIFY(QDir().mkpath(hostApps));
        QVERIFY(QFile::copy(
            QStringLiteral(":/washi/assets/io.github.atrtuun.washi-symbolic.svg"),
            QDir(bundledAssets).filePath(QStringLiteral("io.github.atrtuun.washi-symbolic.svg"))));
        QVERIFY(QFile::copy(
            QStringLiteral(":/washi/assets/io.github.atrtuun.washi-symbolic.svg"),
            QDir(hostApps).filePath(QStringLiteral("io.github.atrtuun.washi-symbolic.svg"))));

        QCOMPARE(washi::sni::resolveIconThemePath(binDir, true, {emptyXdg}), QString());
        QCOMPARE(washi::sni::resolveIconThemePath(binDir, false, {populatedXdg}), QString());
        QCOMPARE(
            washi::sni::resolveIconThemePath(binDir, false, {emptyXdg}),
            QDir::cleanPath(bundledAssets));

        const QMetaObject *mo = adaptor.metaObject();
        QCOMPARE(mo->indexOfMethod("Activate(int,int)"), -1);
        QCOMPARE(mo->indexOfMethod("ProvideXdgActivationToken(QString)"), -1);
        QVERIFY(mo->indexOfSlot("ContextMenu(int,int)") >= 0);
        QVERIFY(mo->indexOfProperty("IconPixmap") >= 0);
    }
};

QTEST_MAIN(ChromeWidgetsTest)
#include "test_chrome_widgets.moc"
