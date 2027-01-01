#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QWidget>
#include <QtTest>

#include "motion.h"
#include "xcb_client.h"
#include "xcursor.h"
#include "xwm.h"

class X11XcursorMotionTest : public QObject {
    Q_OBJECT

private slots:
    void xcursorParsingAndReconcile() {
        const auto res = washi::xcursor::parseCursorResources(
            "Xft.dpi:\t192\nXcursor.size:\t24\nXcursor.theme:\t\"Yaru\"\n");
        QCOMPARE(res.size, std::optional<int>(24));
        QCOMPARE(res.theme, std::optional<std::string>("Yaru"));
        QCOMPARE(washi::xcursor::parseXftDpi("Xft.dpi:\t192\n"), std::optional<int>(192));

        const auto emptyRes = washi::xcursor::parseCursorResources("Xcursor.theme: Adwaita\n");
        QVERIFY(!emptyRes.size.has_value());
        QVERIFY(!emptyRes.theme.has_value());

        QCOMPARE(washi::xcursor::physicalCursorSize(24, 192, 24), std::optional<int>(48));
        QCOMPARE(washi::xcursor::physicalCursorSize(48, 192, 24), std::optional<int>(48));
        QCOMPARE(washi::xcursor::physicalCursorSize(std::nullopt, 192, 24), std::optional<int>(48));
        QCOMPARE(washi::xcursor::physicalCursorSize(24, 96, 24), std::optional<int>(24));
    }

    void xcursorHonorsExistingEnv() {
        qputenv("XCURSOR_SIZE", "32");
        const auto adopted = washi::xcursor::adoptSessionCursor(false, 0.0);
        QVERIFY(!adopted.has_value());
        qunsetenv("XCURSOR_SIZE");
    }

    void xcursorWaylandSocketPathSnapFallback() {
        struct EnvGuard {
            QByteArray name;
            bool hadValue = false;
            QByteArray oldValue;
            explicit EnvGuard(const char *varName) : name(varName) {
                hadValue = qEnvironmentVariableIsSet(varName);
                if (hadValue) {
                    oldValue = qgetenv(varName);
                }
            }
            ~EnvGuard() {
                if (hadValue) {
                    qputenv(name.constData(), oldValue);
                } else {
                    qunsetenv(name.constData());
                }
            }
        };

        EnvGuard guardWayland("WAYLAND_DISPLAY");
        EnvGuard guardRuntime("XDG_RUNTIME_DIR");
        EnvGuard guardSnap("SNAP");

        QTemporaryDir tmpDir;
        QVERIFY(tmpDir.isValid());
        const QString basePath = tmpDir.path();
        const QString snapRuntime = basePath + QStringLiteral("/snap.washi");
        QVERIFY(QDir().mkpath(snapRuntime));

        const QString parentSocket = basePath + QStringLiteral("/wayland-0");
        {
            QFile f(parentSocket);
            QVERIFY(f.open(QIODevice::WriteOnly));
        }

        // Inside Snap, fall back to the parent directory when direct socket is absent.
        qputenv("WAYLAND_DISPLAY", "wayland-0");
        qputenv("XDG_RUNTIME_DIR", snapRuntime.toUtf8());
        qputenv("SNAP", "/snap/washi/x9");
        QCOMPARE(
            washi::xcursor::waylandSocketPath(),
            std::optional<std::string>(parentSocket.toStdString()));

        // Trailing slashes on XDG_RUNTIME_DIR must still resolve to parent socket.
        qputenv("XDG_RUNTIME_DIR", (snapRuntime + QLatin1Char('/')).toUtf8());
        QCOMPARE(
            washi::xcursor::waylandSocketPath(),
            std::optional<std::string>(parentSocket.toStdString()));

        // Outside Snap, do not fall back to the parent directory.
        qunsetenv("SNAP");
        qputenv("XDG_RUNTIME_DIR", snapRuntime.toUtf8());
        const QString directSocket = snapRuntime + QStringLiteral("/wayland-0");
        QCOMPARE(
            washi::xcursor::waylandSocketPath(),
            std::optional<std::string>(directSocket.toStdString()));

        // Prefer the direct socket when present even inside Snap.
        {
            QFile f(directSocket);
            QVERIFY(f.open(QIODevice::WriteOnly));
        }
        qputenv("SNAP", "/snap/washi/x9");
        QCOMPARE(
            washi::xcursor::waylandSocketPath(),
            std::optional<std::string>(directSocket.toStdString()));

        // Absolute WAYLAND_DISPLAY values are returned verbatim.
        qputenv("WAYLAND_DISPLAY", "/custom/wayland-0");
        QCOMPARE(
            washi::xcursor::waylandSocketPath(),
            std::optional<std::string>("/custom/wayland-0"));
    }

    void motionEnvOverrideAndKdeParsing() {
        washi::motion::clearCache();
        qputenv("WASHI_REDUCED_MOTION", "1");
        QVERIFY(washi::motion::reducedMotionEnabled());
        qputenv("WASHI_REDUCED_MOTION", "0");
        QVERIFY(!washi::motion::reducedMotionEnabled());
        qunsetenv("WASHI_REDUCED_MOTION");

        QCOMPARE(
            washi::motion::parseKdeGlobalsReducedMotion(QStringLiteral("[KDE]\nAnimationDurationFactor=0\n")),
            std::optional<bool>(true));
        QCOMPARE(
            washi::motion::parseKdeGlobalsReducedMotion(QStringLiteral("[KDE]\nAnimationDurationFactor=1.0\n")),
            std::optional<bool>(false));
        QVERIFY(!washi::motion::parseKdeGlobalsReducedMotion(QStringLiteral("[General]\nFoo=Bar\n")).has_value());
    }

    void xwmNoOpsCleanlyOffscreen() {
        QWidget w;
        w.resize(100, 100);
        QVERIFY(!washi::xwm::isXcbPlatform());
        QVERIFY(!washi::xwm::hasX11SystemTray());
        QVERIFY(!washi::xwm::nativeWindowSize(&w).has_value());
        // Calling nativeWindowSize must NOT force native handle creation
        QVERIFY(!w.testAttribute(Qt::WA_WState_Created));

        washi::xwm::prepareWindowForMap(&w);
        QVERIFY(!washi::xwm::setAlwaysOnTop(&w, true));
        QVERIFY(!washi::xwm::setCircleInputShape(&w, 12, 48));

        const auto rects = washi::xwm::circleScanlineRects(12, 12, 48);
        QCOMPARE(rects.size(), std::size_t(48));
        QCOMPARE(rects.front().y, 12);
        QCOMPARE(rects.back().y, 59);
    }

    void xwmWireHelpersAndQuietMapOffscreen() {
        const auto emptyHints = washi::xwm::makeNonFocusableWmHints({});
        QCOMPARE(emptyHints.size(), std::size_t(washi::xcb::kWmHintsWordCount));
        QCOMPARE(emptyHints[0], washi::xcb::kIcccmInputHint);
        QCOMPARE(emptyHints[1], uint32_t(0));

        const std::vector<uint32_t> existing{0x21u, 1u, 1u, 0u, 0u, 0u, 0u, 0u, 0x1234u};
        const auto nonFocusable = washi::xwm::makeNonFocusableWmHints(existing);
        QCOMPARE(nonFocusable.size(), existing.size());
        QCOMPARE(nonFocusable[0], uint32_t(0x21u));
        QCOMPARE(nonFocusable[1], uint32_t(0));
        QCOMPARE(nonFocusable[2], uint32_t(1));
        QCOMPARE(nonFocusable[8], uint32_t(0x1234u));

        const auto restored = washi::xwm::makeFocusableWmHints(nonFocusable);
        QCOMPARE(restored[0], uint32_t(0x21u));
        QCOMPARE(restored[1], uint32_t(1));
        QCOMPARE(restored[2], uint32_t(1));
        QCOMPARE(restored[8], uint32_t(0x1234u));

        const std::vector<uint32_t> atoms{10u, 20u, 30u, 20u};
        const std::vector<uint32_t> removed = washi::xwm::removeAtom(atoms, 20u);
        QCOMPARE(removed, (std::vector<uint32_t>{10u, 30u}));

        const std::vector<uint32_t> appended = washi::xwm::appendAtomUnique(removed, 20u);
        QCOMPARE(appended, (std::vector<uint32_t>{10u, 30u, 20u}));
        QCOMPARE(washi::xwm::appendAtomUnique(appended, 20u), appended);

        QWidget w;
        w.resize(120, 90);
        w.setAttribute(Qt::WA_ShowWithoutActivating, false);
        {
            washi::xwm::ScopedQuietMapBatch batch;
            washi::xwm::showWithoutActivating(&w, true);
            QVERIFY(!washi::xwm::hasPendingQuietMap(&w));
        }
        QVERIFY(!washi::xwm::hasPendingQuietMap(&w));
        QVERIFY(w.isVisible());
        QVERIFY(!w.testAttribute(Qt::WA_ShowWithoutActivating));
        QVERIFY(washi::xwm::raiseWindow(&w));
        w.close();
    }
};

QTEST_MAIN(X11XcursorMotionTest)
#include "test_x11_xcursor_motion.moc"
