#include <QAction>
#include <QApplication>
#include <QDBusMetaType>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPushButton>
#include <QSlider>
#include <QStyle>
#include <QStyleOptionSlider>
#include <QTemporaryDir>
#include <QWheelEvent>
#include <QtTest>

#include <algorithm>
#include <cmath>

#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include "config.h"
#include "focus_ring.h"
#include "instance_server.h"
#include "single_instance.h"
#include "sni_suppressor.h"
#include "theme.h"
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
        menu.adjustSize();
        const QImage menuImg = menu.grab().toImage();
        const double menuDpr = menuImg.devicePixelRatio();
        auto menuPixel = [&](int lx, int ly) {
            const int px = std::clamp(
                static_cast<int>(std::llround(lx * menuDpr)), 0, menuImg.width() - 1);
            const int py = std::clamp(
                static_cast<int>(std::llround(ly * menuDpr)), 0, menuImg.height() - 1);
            return menuImg.pixelColor(px, py);
        };
        const QColor menuBorderColor(QLatin1String(washi::theme::kMenuBorderColor));
        const QColor menuBgColor(QLatin1String(washi::theme::kMenuBgColor));
        const QColor leftEdge = menuPixel(0, menu.height() / 2);
        const QColor topEdge = menuPixel(menu.width() / 2, 0);
        QVERIFY(leftEdge.lightness() > menuBgColor.lightness());
        QVERIFY(topEdge.lightness() > menuBgColor.lightness());
        QVERIFY(std::abs(leftEdge.red() - menuBorderColor.red()) <= 12);
        QVERIFY(std::abs(topEdge.red() - menuBorderColor.red()) <= 12);

        QWidget overlayHost;
        overlayHost.resize(120, 80);
        const QColor overlayColor(QStringLiteral("#404040"));
        washi::widgets::RoundedHairlineOverlay overlay(
            &overlayHost, washi::config::kCornerRadiusPx, overlayColor, &overlayHost);
        QVERIFY(overlay.testAttribute(Qt::WA_TransparentForMouseEvents));
        QCOMPARE(overlay.focusPolicy(), Qt::NoFocus);
        QCOMPARE(overlay.geometry(), overlayHost.rect());
        overlayHost.show();
        overlayHost.resize(160, 100);
        QApplication::processEvents();
        QCOMPARE(overlay.geometry(), overlayHost.rect());
        const QImage overlayImg = overlay.grab().toImage();
        const double overlayDpr = overlayImg.devicePixelRatio();
        const int midPy = std::clamp(
            static_cast<int>(std::llround((overlay.height() / 2) * overlayDpr)),
            0,
            overlayImg.height() - 1);
        const int midPx = std::clamp(
            static_cast<int>(std::llround((overlay.width() / 2) * overlayDpr)),
            0,
            overlayImg.width() - 1);
        QVERIFY(overlayImg.pixelColor(0, midPy).alpha() > 200);
        QCOMPARE(overlayImg.pixelColor(midPx, midPy).alpha(), 0);
        overlayHost.close();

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

    void washiSliderClickDragKeyboardWheelAndDisabledState() {
        washi::focus_ring::install(*qApp);

        QWidget host;
        host.setPalette(washi::theme::darkPalette());
        host.resize(300, 80);

        auto *otherBtn = new QPushButton(QStringLiteral("Other"), &host);
        otherBtn->setGeometry(10, 44, 80, 24);

        auto *slider = new washi::widgets::WashiSlider(Qt::Horizontal, &host);
        slider->setRange(10, 100);
        slider->setSingleStep(1);
        slider->setPageStep(10);
        slider->setValue(30);
        slider->setGeometry(10, 10, 260, 20);

        host.show();
        host.activateWindow();
        QApplication::processEvents();

        QCOMPARE(slider->cursor().shape(), Qt::PointingHandCursor);

        auto makeOpt = [](const QSlider &s) {
            QStyleOptionSlider opt;
            opt.initFrom(&s);
            opt.orientation = s.orientation();
            opt.minimum = s.minimum();
            opt.maximum = s.maximum();
            opt.sliderPosition = s.sliderPosition();
            opt.sliderValue = s.value();
            opt.singleStep = s.singleStep();
            opt.pageStep = s.pageStep();
            opt.upsideDown =
                (s.orientation() == Qt::Horizontal)
                    ? (s.invertedAppearance() != (s.layoutDirection() == Qt::RightToLeft))
                    : (!s.invertedAppearance());
            return opt;
        };

        auto expectedForX = [&](int x) {
            const QStyleOptionSlider opt = makeOpt(*slider);
            const QRect gr = slider->style()->subControlRect(
                QStyle::CC_Slider, &opt, QStyle::SC_SliderGroove, slider);
            const QRect sr = slider->style()->subControlRect(
                QStyle::CC_Slider, &opt, QStyle::SC_SliderHandle, slider);
            const int span = (gr.right() - sr.width() + 1) - gr.x();
            const int pos = x - (sr.center().x() - sr.left()) - gr.x();
            return QStyle::sliderValueFromPosition(
                slider->minimum(), slider->maximum(), pos, span, opt.upsideDown);
        };

        const int midY = slider->height() / 2;

        // 1. Clicking ahead of knob jumps directly to clicked position (not +pageStep).
        QTest::mouseClick(slider, Qt::LeftButton, Qt::NoModifier, QPoint(200, midY));
        QApplication::processEvents();
        QVERIFY(std::abs(slider->value() - expectedForX(200)) <= 1);
        QVERIFY(slider->value() > 65);

        // 2. Clicking in the top/bottom margins outside the 4 px groove still jumps properly.
        QTest::mouseClick(slider, Qt::LeftButton, Qt::NoModifier, QPoint(220, 1));
        QApplication::processEvents();
        QVERIFY(std::abs(slider->value() - expectedForX(220)) <= 1);
        QVERIFY(slider->value() > 75);

        QTest::mouseClick(
            slider, Qt::LeftButton, Qt::NoModifier, QPoint(60, slider->height() - 2));
        QApplication::processEvents();
        QVERIFY(std::abs(slider->value() - expectedForX(60)) <= 1);
        QVERIFY(slider->value() < 35);

        // 3. Extreme left and right edges clamp cleanly to minimum/maximum.
        QTest::mouseClick(slider, Qt::LeftButton, Qt::NoModifier, QPoint(0, midY));
        QCOMPARE(slider->value(), 10);
        QTest::mouseClick(
            slider, Qt::LeftButton, Qt::NoModifier, QPoint(slider->width() - 1, midY));
        QCOMPARE(slider->value(), 100);

        // 4. Clicking on track and dragging updates smoothly, fires signals, and paints pressed green handle.
        slider->setValue(25);
        QApplication::processEvents();

        QSignalSpy pressedSpy(slider, &QSlider::sliderPressed);
        QSignalSpy movedSpy(slider, &QSlider::sliderMoved);
        QSignalSpy valueSpy(slider, &QSlider::valueChanged);
        QSignalSpy releasedSpy(slider, &QSlider::sliderReleased);

        QTest::mousePress(slider, Qt::LeftButton, Qt::NoModifier, QPoint(140, midY));
        QApplication::processEvents();
        QVERIFY(slider->isSliderDown());
        const int valAtPress = slider->value();
        QVERIFY(valAtPress > 50);

        {
            const QStyleOptionSlider opt = makeOpt(*slider);
            const QRect sr = slider->style()->subControlRect(
                QStyle::CC_Slider, &opt, QStyle::SC_SliderHandle, slider);
            const QImage pressedImg = slider->grab().toImage();
            const double dpr = pressedImg.devicePixelRatio();
            const int px = std::clamp(
                static_cast<int>(std::llround(sr.center().x() * dpr)), 0, pressedImg.width() - 1);
            const int py = std::clamp(
                static_cast<int>(std::llround(sr.center().y() * dpr)), 0, pressedImg.height() - 1);
            const QColor handlePx = pressedImg.pixelColor(px, py);
            QVERIFY(handlePx.green() > handlePx.red() + 40);
        }

        const QPoint movePt1(185, midY);
        QMouseEvent move1(
            QEvent::MouseMove,
            QPointF(movePt1),
            QPointF(slider->mapToGlobal(movePt1)),
            Qt::LeftButton,
            Qt::LeftButton,
            Qt::NoModifier);
        QCoreApplication::sendEvent(slider, &move1);
        const int valMove1 = slider->value();
        QVERIFY(valMove1 > valAtPress);

        const QPoint movePt2(220, midY);
        QMouseEvent move2(
            QEvent::MouseMove,
            QPointF(movePt2),
            QPointF(slider->mapToGlobal(movePt2)),
            Qt::LeftButton,
            Qt::LeftButton,
            Qt::NoModifier);
        QCoreApplication::sendEvent(slider, &move2);
        const int valMove2 = slider->value();
        QVERIFY(valMove2 > valMove1);

        QTest::mouseRelease(slider, Qt::LeftButton, Qt::NoModifier, movePt2);
        QApplication::processEvents();
        QVERIFY(!slider->isSliderDown());
        QCOMPARE(pressedSpy.count(), 1);
        QVERIFY(movedSpy.count() >= 2);
        QVERIFY(valueSpy.count() >= 3);
        QCOMPARE(releasedSpy.count(), 1);

        // 5. Pressing directly on the handle preserves grab offset (no jump on press) and drags smoothly.
        slider->setValue(50);
        QApplication::processEvents();
        {
            const QStyleOptionSlider opt = makeOpt(*slider);
            const QRect gr = slider->style()->subControlRect(
                QStyle::CC_Slider, &opt, QStyle::SC_SliderGroove, slider);
            const QRect sr = slider->style()->subControlRect(
                QStyle::CC_Slider, &opt, QStyle::SC_SliderHandle, slider);
            const int grabX = std::min(sr.right() - 1, sr.center().x() + 4);
            QTest::mousePress(slider, Qt::LeftButton, Qt::NoModifier, QPoint(grabX, midY));
            QCOMPARE(slider->value(), 50);

            const QPoint dragPt(grabX + 40, midY);
            QMouseEvent dragEvt(
                QEvent::MouseMove,
                QPointF(dragPt),
                QPointF(slider->mapToGlobal(dragPt)),
                Qt::LeftButton,
                Qt::LeftButton,
                Qt::NoModifier);
            QCoreApplication::sendEvent(slider, &dragEvt);
            const int span = (gr.right() - sr.width() + 1) - gr.x();
            const int expectedDragged = QStyle::sliderValueFromPosition(
                slider->minimum(),
                slider->maximum(),
                (sr.left() + 40) - gr.x(),
                span,
                opt.upsideDown);
            QVERIFY(std::abs(slider->value() - expectedDragged) <= 1);
            QTest::mouseRelease(slider, Qt::LeftButton, Qt::NoModifier, dragPt);
        }

        // 6. Rapid double-click on the track moves to and keeps the clicked position.
        QTest::mouseDClick(slider, Qt::LeftButton, Qt::NoModifier, QPoint(70, midY));
        QVERIFY(slider->isSliderDown());
        QTest::mouseRelease(slider, Qt::LeftButton, Qt::NoModifier, QPoint(70, midY));
        QApplication::processEvents();
        QVERIFY(!slider->isSliderDown());
        QVERIFY(std::abs(slider->value() - expectedForX(70)) <= 1);

        // 7. Inverted appearance maps left/right clicks in reverse.
        slider->setInvertedAppearance(true);
        QTest::mouseClick(
            slider, Qt::LeftButton, Qt::NoModifier, QPoint(slider->width() - 10, midY));
        QVERIFY(slider->value() <= 20);
        QTest::mouseClick(slider, Qt::LeftButton, Qt::NoModifier, QPoint(10, midY));
        QVERIFY(slider->value() >= 90);
        slider->setInvertedAppearance(false);

        // 8. Keyboard focus ring (AC-032) & standard key stepping, plus wheel events.
        otherBtn->setFocus(Qt::OtherFocusReason);
        QApplication::processEvents();
        slider->setFocus(Qt::TabFocusReason);
        QApplication::processEvents();
        QVERIFY(washi::focus_ring::isFocusVisible(slider));
        QVERIFY(slider->property(washi::focus_ring::kKeyboardFocusProperty).toBool());

        slider->setValue(50);
        QTest::keyClick(slider, Qt::Key_Right);
        QCOMPARE(slider->value(), 51);
        QTest::keyClick(slider, Qt::Key_Up);
        QCOMPARE(slider->value(), 52);
        QTest::keyClick(slider, Qt::Key_Left);
        QCOMPARE(slider->value(), 51);
        QTest::keyClick(slider, Qt::Key_Down);
        QCOMPARE(slider->value(), 50);
        QTest::keyClick(slider, Qt::Key_PageUp);
        QCOMPARE(slider->value(), 60);
        QTest::keyClick(slider, Qt::Key_PageDown);
        QCOMPARE(slider->value(), 50);
        QTest::keyClick(slider, Qt::Key_Home);
        QCOMPARE(slider->value(), 10);
        QTest::keyClick(slider, Qt::Key_End);
        QCOMPARE(slider->value(), 100);

        QTest::mouseClick(slider, Qt::LeftButton, Qt::NoModifier, QPoint(130, midY));
        QApplication::processEvents();
        QVERIFY(slider->hasFocus());
        QVERIFY(!washi::focus_ring::isFocusVisible(slider));
        QVERIFY(!slider->property(washi::focus_ring::kKeyboardFocusProperty).toBool());
        const int beforeKey = slider->value();
        QTest::keyClick(slider, Qt::Key_Right);
        QCOMPARE(slider->value(), beforeKey + 1);

        const int beforeWheel = slider->value();
        QWheelEvent wheelUp(
            QPointF(130, midY),
            QPointF(slider->mapToGlobal(QPoint(130, midY))),
            QPoint(0, 0),
            QPoint(0, 120),
            Qt::NoButton,
            Qt::NoModifier,
            Qt::NoScrollPhase,
            false);
        QCoreApplication::sendEvent(slider, &wheelUp);
        QVERIFY(slider->value() > beforeWheel);

        const int afterWheelUp = slider->value();
        QWheelEvent wheelDown(
            QPointF(130, midY),
            QPointF(slider->mapToGlobal(QPoint(130, midY))),
            QPoint(0, 0),
            QPoint(0, -120),
            Qt::NoButton,
            Qt::NoModifier,
            Qt::NoScrollPhase,
            false);
        QCoreApplication::sendEvent(slider, &wheelDown);
        QVERIFY(slider->value() < afterWheelUp);

        // 9. Disabled appearance removes active green fill and cancels any active drag.
        slider->setValue(70);
        QApplication::processEvents();
        auto hasGreenDominantPixel = [](const QImage &img) {
            for (int y = 0; y < img.height(); ++y) {
                for (int x = 0; x < img.width(); ++x) {
                    const QColor c = img.pixelColor(x, y);
                    if (c.alpha() > 0 && c.green() > c.red() + 40 && c.green() > c.blue() + 20) {
                        return true;
                    }
                }
            }
            return false;
        };
        QVERIFY(hasGreenDominantPixel(slider->grab().toImage()));

        slider->setEnabled(false);
        QApplication::processEvents();
        QVERIFY(!hasGreenDominantPixel(slider->grab().toImage()));

        slider->setEnabled(true);
        QTest::mousePress(slider, Qt::LeftButton, Qt::NoModifier, QPoint(150, midY));
        QVERIFY(slider->isSliderDown());
        slider->setEnabled(false);
        QVERIFY(!slider->isSliderDown());

        slider->setEnabled(true);
        QTest::mousePress(slider, Qt::LeftButton, Qt::NoModifier, QPoint(150, midY));
        QVERIFY(slider->isSliderDown());
        slider->hide();
        QVERIFY(!slider->isSliderDown());

        host.close();
    }
};

QTEST_MAIN(ChromeWidgetsTest)
#include "test_chrome_widgets.moc"
