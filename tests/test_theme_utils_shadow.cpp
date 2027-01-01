#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QLabel>
#include <QPainter>
#include <QPen>
#include <QTemporaryDir>
#include <QtTest>

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>

#include "app_identity.h"
#include "config.h"
#include "decorator_manager.h"
#include "file_picker.h"
#include "note_decorator.h"
#include "shadow.h"
#include "theme.h"
#include "utils.h"

class ThemeUtilsShadowTest : public QObject {
    Q_OBJECT

private slots:
    void darkPaletteContrastAndPinning() {
        const QPalette pal = washi::theme::darkPalette();
        QVERIFY(washi::theme::isDarkPalette(pal));
        QVERIFY(washi::theme::paletteIsUsable(pal));

        const double winTextRatio = washi::theme::contrastRatio(
            pal.color(QPalette::WindowText), pal.color(QPalette::Window));
        QVERIFY(winTextRatio >= 4.5);

        washi::theme::install(*qGuiApp);
        const QFont f = washi::theme::installAppFont(*qGuiApp);
        QCOMPARE(f.families().first(), QStringLiteral("Noto Sans"));

        QWidget cardHost;
        washi::theme::pinPalette(&cardHost, QString::fromLatin1(washi::theme::kChromeCardColor));
        QCOMPARE(cardHost.palette().color(QPalette::Window), QColor("#242424"));

        washi::theme::ThemedLabel lbl(
            QStringLiteral("Hint"), washi::theme::ThemedLabel::Role::Secondary, 9.5, true);
        QCOMPARE(lbl.foregroundRole(), QPalette::PlaceholderText);
        QCOMPARE(lbl.styleSheet(), QString());
        QCOMPARE(lbl.font().weight(), QFont::DemiBold);
    }

    void trayIconFallbackAndMenuSymbolicNames() {
        const QByteArray savedPlatformTheme = qgetenv("QT_QPA_PLATFORMTHEME");
        const QByteArray savedXdgDataHome = qgetenv("XDG_DATA_HOME");
        const QByteArray savedXdgDataDirs = qgetenv("XDG_DATA_DIRS");

        auto restoreEnv = [&]() {
            if (savedPlatformTheme.isNull()) {
                qunsetenv("QT_QPA_PLATFORMTHEME");
            } else {
                qputenv("QT_QPA_PLATFORMTHEME", savedPlatformTheme);
            }
            if (savedXdgDataHome.isNull()) {
                qunsetenv("XDG_DATA_HOME");
            } else {
                qputenv("XDG_DATA_HOME", savedXdgDataHome);
            }
            if (savedXdgDataDirs.isNull()) {
                qunsetenv("XDG_DATA_DIRS");
            } else {
                qputenv("XDG_DATA_DIRS", savedXdgDataDirs);
            }
            washi::utils::clearCachesForTest();
        };

        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString emptyData = QDir(tmp.path()).filePath(QStringLiteral("empty_xdg"));
        QVERIFY(QDir().mkpath(emptyData));

        qunsetenv("QT_QPA_PLATFORMTHEME");
        qputenv("XDG_DATA_HOME", emptyData.toUtf8());
        qputenv("XDG_DATA_DIRS", emptyData.toUtf8());
        washi::utils::clearCachesForTest();

        const QIcon tray = washi::utils::createTrayIcon();
        QVERIFY(!tray.isNull());
        QCOMPARE(tray.name(), QStringLiteral("io.github.atrtuun.washi-symbolic"));

        const QPixmap pm1x = tray.pixmap(QSize(24, 24), 1.0);
        const QPixmap pm2x = tray.pixmap(QSize(24, 24), 2.0);
        QCOMPARE(pm1x.size(), QSize(24, 24));
        QCOMPARE(pm1x.devicePixelRatio(), 1.0);
        QCOMPARE(pm2x.size(), QSize(48, 48));
        QCOMPARE(pm2x.devicePixelRatio(), 2.0);

        const QImage pmImg = pm1x.toImage();
        bool hasChroma = false;
        for (int y = 0; y < pmImg.height() && !hasChroma; ++y) {
            for (int x = 0; x < pmImg.width(); ++x) {
                const QColor c = pmImg.pixelColor(x, y);
                if (c.alpha() > 200 && std::abs(c.red() - c.blue()) > 60) {
                    hasChroma = true;
                    break;
                }
            }
        }
        QVERIFY2(hasChroma, "Tray fallback pixmap must render full-color app_icon.png");

        // Under KDE platform theme without host hicolor symbolic SVG, iconName() clears
        // so KDEPlatformSystemTrayIcon uses the full-color pixmap fallback.
        qputenv("QT_QPA_PLATFORMTHEME", "kde");
        washi::utils::clearCachesForTest();
        QVERIFY(!washi::utils::hasInstalledSymbolicTrayIcon({emptyData}));
        const QIcon kdeNoHicolorTray = washi::utils::createTrayIcon();
        QVERIFY(!kdeNoHicolorTray.isNull());
        QCOMPARE(kdeNoHicolorTray.name(), QString());
        QVERIFY(!kdeNoHicolorTray.pixmap(QSize(22, 22), 1.0).isNull());

        // When host hicolor has io.github.atrtuun.washi-symbolic.svg, KDE keeps iconName().
        const QString populatedXdg = QDir(tmp.path()).filePath(QStringLiteral("xdg_with_icon"));
        const QString appsDir =
            QDir(populatedXdg).filePath(QStringLiteral("icons/hicolor/scalable/apps"));
        QVERIFY(QDir().mkpath(appsDir));
        QVERIFY(QFile::copy(
            QStringLiteral(":/washi/assets/io.github.atrtuun.washi-symbolic.svg"),
            QDir(appsDir).filePath(QStringLiteral("io.github.atrtuun.washi-symbolic.svg"))));
        qputenv("XDG_DATA_DIRS", populatedXdg.toUtf8());
        washi::utils::clearCachesForTest();
        QVERIFY(washi::utils::hasInstalledSymbolicTrayIcon());
        QCOMPARE(
            washi::utils::createTrayIcon().name(),
            QStringLiteral("io.github.atrtuun.washi-symbolic"));

        // Tray menu icons carry standard Freedesktop -symbolic iconName() plus Tabler fallback,
        // while in-app Tabler icons keep empty iconName().
        const QIcon trayMenuAdd = washi::utils::createTrayMenuIcon(
            QStringLiteral("plus"), QStringLiteral("list-add-symbolic"), QStringLiteral("#ffffff"), 18);
        QCOMPARE(trayMenuAdd.name(), QStringLiteral("list-add-symbolic"));
        const QPixmap addPm = trayMenuAdd.pixmap(QSize(18, 18), 1.0);
        QCOMPARE(addPm.size(), QSize(18, 18));
        QVERIFY(!addPm.isNull());
        QCOMPARE(washi::utils::createPlusIcon(QStringLiteral("#ffffff"), 18).name(), QString());

        restoreEnv();
    }

    void iconsGeometryAndTitleHelpers() {
        QVERIFY(!washi::utils::createTrayIcon().isNull());
        QVERIFY(!washi::utils::createAppIcon().isNull());
        QVERIFY(!washi::utils::appIconPixmap(32).isNull());
        QVERIFY(!washi::utils::brandPixmap(24, QStringLiteral("#1a1a1a")).isNull());

        const double appDpr = qGuiApp ? static_cast<double>(qGuiApp->devicePixelRatio()) : 1.0;
        const double expectedDpr =
            std::round(std::clamp(appDpr, 1.0, 4.0) * 1000.0) / 1000.0;
        const int expectedPhys = static_cast<int>(std::llround(24 * expectedDpr));
        const QPixmap plusPm =
            washi::utils::iconPixmap(QStringLiteral("plus"), QStringLiteral("#ffffff"), 24);
        QVERIFY(!plusPm.isNull());
        QCOMPARE(plusPm.devicePixelRatio(), expectedDpr);
        QCOMPARE(plusPm.size(), QSize(expectedPhys, expectedPhys));
        const QImage img = plusPm.toImage();
        bool hasNonTransparent = false;
        for (int y = 0; y < img.height() && !hasNonTransparent; ++y) {
            for (int x = 0; x < img.width(); ++x) {
                if (qAlpha(img.pixel(x, y)) > 0) {
                    hasNonTransparent = true;
                    break;
                }
            }
        }
        QVERIFY(hasNonTransparent);

        const QPixmap plus2x = washi::utils::iconPixmap(
            QStringLiteral("plus"), QStringLiteral("#ffffff"), 24, 0.0, 2.0);
        QCOMPARE(plus2x.devicePixelRatio(), 2.0);
        QCOMPARE(plus2x.size(), QSize(48, 48));

        const QPixmap plus15x = washi::utils::iconPixmap(
            QStringLiteral("plus"), QStringLiteral("#ffffff"), 24, 0.0, 1.5);
        QCOMPARE(plus15x.devicePixelRatio(), 1.5);
        QCOMPARE(plus15x.size(), QSize(36, 36));

        QCOMPARE(washi::utils::appIconPixmap(32, 1.0).size(), QSize(32, 32));
        QCOMPARE(washi::utils::appIconPixmap(32, 1.0).devicePixelRatio(), 1.0);
        QCOMPARE(washi::utils::appIconPixmap(32, 2.0).size(), QSize(64, 64));
        QCOMPARE(washi::utils::appIconPixmap(32, 2.0).devicePixelRatio(), 2.0);

        QCOMPARE(
            washi::utils::brandPixmap(24, QStringLiteral("#1a1a1a"), 1.0).size(),
            QSize(24, 24));
        QCOMPARE(
            washi::utils::brandPixmap(24, QStringLiteral("#1a1a1a"), 1.0).devicePixelRatio(),
            1.0);
        QCOMPARE(
            washi::utils::brandPixmap(24, QStringLiteral("#1a1a1a"), 2.0).size(),
            QSize(48, 48));
        QCOMPARE(
            washi::utils::brandPixmap(24, QStringLiteral("#1a1a1a"), 2.0).devicePixelRatio(),
            2.0);

        const QIcon plusIcon = washi::utils::createPlusIcon(QStringLiteral("#ffffff"), 16);
        const QPixmap icon1x = plusIcon.pixmap(QSize(16, 16), 1.0);
        const QPixmap icon2x = plusIcon.pixmap(QSize(16, 16), 2.0);
        const QPixmap icon15x = plusIcon.pixmap(QSize(16, 16), 1.5);
        QCOMPARE(icon1x.size(), QSize(16, 16));
        QCOMPARE(icon1x.devicePixelRatio(), 1.0);
        QCOMPARE(icon2x.size(), QSize(32, 32));
        QCOMPARE(icon2x.devicePixelRatio(), 2.0);
        QCOMPARE(icon15x.size(), QSize(24, 24));
        QCOMPARE(icon15x.devicePixelRatio(), 1.5);

        const QImage normImg = icon1x.toImage();
        const QImage disImg =
            plusIcon.pixmap(QSize(16, 16), 1.0, QIcon::Disabled, QIcon::Off).toImage();
        int maxNormAlpha = 0;
        int maxDisAlpha = 0;
        for (int y = 0; y < normImg.height(); ++y) {
            for (int x = 0; x < normImg.width(); ++x) {
                maxNormAlpha = std::max(maxNormAlpha, qAlpha(normImg.pixel(x, y)));
                maxDisAlpha = std::max(maxDisAlpha, qAlpha(disImg.pixel(x, y)));
            }
        }
        QVERIFY(maxNormAlpha > 200);
        QVERIFY(maxDisAlpha > 0 && maxDisAlpha < maxNormAlpha);

        const QIcon pinIcon = washi::utils::createPinIcon(
            QStringLiteral("#ffffff"), 16, false, QStringLiteral("#4caf50"));
        QVERIFY(
            pinIcon.pixmap(QSize(16, 16), 1.0, QIcon::Normal, QIcon::Off).toImage() !=
            pinIcon.pixmap(QSize(16, 16), 1.0, QIcon::Normal, QIcon::On).toImage());

        const QIcon trashIcon = washi::utils::createTrashIcon(
            QStringLiteral("#ffffff"), 18, QStringLiteral("#e57373"));
        QVERIFY(
            trashIcon.pixmap(QSize(18, 18), 1.0, QIcon::Normal, QIcon::Off).toImage() !=
            trashIcon.pixmap(QSize(18, 18), 1.0, QIcon::Active, QIcon::Off).toImage());

        QCOMPARE(
            washi::utils::deriveTitleFromText(QStringLiteral("\n  Buy oat milk tomorrow  \nsecond line")),
            QStringLiteral("Buy oat"));
        QCOMPARE(washi::utils::deriveTitleFromText(QString()), QStringLiteral("New Note"));
        QVERIFY(washi::utils::isDarkColor(QStringLiteral("#2E3436")));
        QVERIFY(!washi::utils::isDarkColor(QStringLiteral("#FFF176")));

        QWidget src;
        src.setGeometry(120, 140, 320, 260);
        const QByteArray saved = src.saveGeometry();
        const auto decoded = washi::utils::decodeSavedGeometry(saved);
        QVERIFY(decoded.has_value());
        QCOMPARE(decoded->size(), QSize(320, 260));

        QWidget dst;
        const auto restored = washi::utils::restoreFramelessGeometry(&dst, saved, 240, 160, false);
        QVERIFY(restored.has_value());
        QCOMPARE(dst.size(), QSize(320, 260));
    }

    void smallTablerIconsPreserveDotsAndGridClarity() {
        auto countInkInRect = [](const QImage &img, const QRect &rect, int alphaThresh) {
            int count = 0;
            for (int y = rect.top(); y <= rect.bottom(); ++y) {
                for (int x = rect.left(); x <= rect.right(); ++x) {
                    if (qAlpha(img.pixel(x, y)) > alphaThresh) {
                        ++count;
                    }
                }
            }
            return count;
        };

        // 1. 12 px opacity at 1x must retain its interior 0.01-unit dot grid.
        const QPixmap op1x = washi::utils::iconPixmap(
            QStringLiteral("opacity"), QStringLiteral("#cccccc"), 12, 0.0, 1.0);
        QCOMPARE(op1x.size(), QSize(12, 12));
        QCOMPARE(op1x.devicePixelRatio(), 1.0);
        const int op1xInner = countInkInRect(op1x.toImage(), QRect(2, 2, 8, 8), 64);
        QVERIFY2(
            op1xInner >= 10,
            qPrintable(QStringLiteral("Expected >=10 inner dot pixels in 12px opacity, got %1")
                           .arg(op1xInner)));

        // 2. 12 px list at 1x must retain all left bullet dots.
        const QPixmap list1x = washi::utils::iconPixmap(
            QStringLiteral("list"), QStringLiteral("#cccccc"), 12, 0.0, 1.0);
        QCOMPARE(list1x.size(), QSize(12, 12));
        const int listBullets = countInkInRect(list1x.toImage(), QRect(1, 0, 3, 12), 64);
        QVERIFY2(
            listBullets >= 3,
            qPrintable(QStringLiteral("Expected >=3 left bullet pixels in 12px list, got %1")
                           .arg(listBullets)));

        // 3. 12 px select-all at 1x must retain outer dotted perimeter cleanly.
        const QImage sel1x = washi::utils::iconPixmap(
                                 QStringLiteral("select-all"), QStringLiteral("#cccccc"), 12, 0.0, 1.0)
                                 .toImage();
        int borderDots = 0;
        for (int y = 0; y < 12; ++y) {
            for (int x = 0; x < 12; ++x) {
                if ((x <= 2 || x >= 9 || y <= 2 || y >= 9) && qAlpha(sel1x.pixel(x, y)) > 32) {
                    ++borderDots;
                }
            }
        }
        QVERIFY2(
            borderDots >= 24,
            qPrintable(QStringLiteral("Expected >=24 border dot pixels in 12px select-all, got %1")
                           .arg(borderDots)));

        // 3b. 18 px select-all at 1x (WashiMenu size) preserves outer dotted perimeter strongly.
        const QImage sel18 = washi::utils::iconPixmap(
                                 QStringLiteral("select-all"), QStringLiteral("#ffffff"), 18, 0.0, 1.0)
                                 .toImage();
        int borderDots18 = 0;
        for (int y = 0; y < 18; ++y) {
            for (int x = 0; x < 18; ++x) {
                if ((x <= 3 || x >= 14 || y <= 3 || y >= 14) && qAlpha(sel18.pixel(x, y)) > 100) {
                    ++borderDots18;
                }
            }
        }
        QVERIFY2(
            borderDots18 >= 32,
            qPrintable(QStringLiteral("Expected >=32 border dot pixels in 18px select-all, got %1")
                           .arg(borderDots18)));

        // 4. 12 px opacity at 2x (24x24 physical) preserves interior dot grid smoothly.
        const QPixmap op2x = washi::utils::iconPixmap(
            QStringLiteral("opacity"), QStringLiteral("#cccccc"), 12, 0.0, 2.0);
        QCOMPARE(op2x.size(), QSize(24, 24));
        QCOMPARE(op2x.devicePixelRatio(), 2.0);
        const int op2xInner = countInkInRect(op2x.toImage(), QRect(5, 5, 14, 14), 32);
        QVERIFY2(
            op2xInner >= 30,
            qPrintable(QStringLiteral("Expected >=30 inner dot pixels in 24px opacity, got %1")
                           .arg(op2xInner)));

        // 5. 18 px align-left at 1x keeps consistent horizontal bar weights and smooth AA.
        const QImage al18 = washi::utils::iconPixmap(
                                QStringLiteral("align-left"), QStringLiteral("#ffffff"), 18, 0.0, 1.0)
                                .toImage();
        int topMass = 0;
        int midMass = 0;
        int botMass = 0;
        for (int y = 2; y <= 6; ++y) {
            topMass += qAlpha(al18.pixel(7, y));
        }
        for (int y = 7; y <= 10; ++y) {
            midMass += qAlpha(al18.pixel(7, y));
        }
        for (int y = 11; y <= 15; ++y) {
            botMass += qAlpha(al18.pixel(7, y));
        }
        QVERIFY(topMass > 255);
        QCOMPARE(topMass, botMass);
        QVERIFY2(
            std::abs(midMass - topMass) <= topMass * 0.15,
            qPrintable(QStringLiteral("Inconsistent align-left bar weight: top=%1 mid=%2")
                           .arg(topMass)
                           .arg(midMass)));
        int aaPixels = 0;
        for (int y = 0; y < 18; ++y) {
            for (int x = 0; x < 18; ++x) {
                const int a = qAlpha(al18.pixel(x, y));
                if (a > 16 && a < 240) {
                    ++aaPixels;
                }
            }
        }
        QVERIFY2(
            aaPixels >= 20,
            qPrintable(QStringLiteral("Expected smooth AA pixels in 18px align-left, got %1")
                           .arg(aaPixels)));

        // 6. 18 px device-desktop at 1x keeps consistent top/bottom bezel mass (excluding stand base at y>=14).
        const QImage desk18 =
            washi::utils::iconPixmap(
                QStringLiteral("device-desktop"), QStringLiteral("#ffffff"), 18, 0.0, 1.0)
                .toImage();
        int deskTopMass = 0;
        int deskBotMass = 0;
        for (int y = 1; y <= 4; ++y) {
            deskTopMass += qAlpha(desk18.pixel(9, y));
        }
        for (int y = 10; y <= 13; ++y) {
            deskBotMass += qAlpha(desk18.pixel(9, y));
        }
        QVERIFY(deskTopMass > 255 && deskBotMass > 255);
        QVERIFY2(
            std::abs(deskTopMass - deskBotMass) <= std::max(deskTopMass, deskBotMass) * 0.20,
            qPrintable(QStringLiteral("Inconsistent device-desktop bezel weight: top=%1 bot=%2")
                           .arg(deskTopMass)
                           .arg(deskBotMass)));

        // 7. 16 px plus at 1x keeps balanced horizontal/vertical arm ink mass and crisp peak.
        const QImage plus16 = washi::utils::iconPixmap(
                                  QStringLiteral("plus"), QStringLiteral("#ffffff"), 16, 0.0, 1.0)
                                  .toImage();
        int hArmMass = 0;
        int vArmMass = 0;
        int peakPlusAlpha = 0;
        for (int i = 0; i < 16; ++i) {
            hArmMass += qAlpha(plus16.pixel(4, i));
            vArmMass += qAlpha(plus16.pixel(i, 4));
            for (int j = 0; j < 16; ++j) {
                peakPlusAlpha = std::max(peakPlusAlpha, qAlpha(plus16.pixel(i, j)));
            }
        }
        QVERIFY(std::abs(hArmMass - vArmMass) <= 2);
        QVERIFY(peakPlusAlpha >= 220);
    }

    void shadowCachesAndPaints() {
        const auto &bodyProf = washi::config::kShadowBodyExpanded;
        const auto patch1 = washi::shadow::roundedShadowPatch(
            2.0, bodyProf.blur, bodyProf.offsetY, bodyProf.alpha, washi::config::kShadowGutter, 8);
        const auto patch2 = washi::shadow::roundedShadowPatch(
            2.0, bodyProf.blur, bodyProf.offsetY, bodyProf.alpha, washi::config::kShadowGutter, 8);
        QCOMPARE(patch1.pixmap.cacheKey(), patch2.pixmap.cacheKey());

        auto verifyZeroOuterPerimeter = [](const QImage &img) {
            const int w = img.width();
            const int h = img.height();
            for (int x = 0; x < w; ++x) {
                QCOMPARE(img.pixelColor(x, 0).alpha(), 0);
                QCOMPARE(img.pixelColor(x, h - 1).alpha(), 0);
            }
            for (int y = 0; y < h; ++y) {
                QCOMPARE(img.pixelColor(0, y).alpha(), 0);
                QCOMPARE(img.pixelColor(w - 1, y).alpha(), 0);
            }
        };

        for (double dpr : {1.0, 2.0}) {
            const auto bodyPatch = washi::shadow::roundedShadowPatch(
                dpr,
                bodyProf.blur,
                bodyProf.offsetY,
                bodyProf.alpha,
                washi::config::kShadowGutter,
                8);
            const QImage patchImg = bodyPatch.pixmap.toImage();
            verifyZeroOuterPerimeter(patchImg);
            const double d = bodyPatch.pixmap.devicePixelRatio();
            QVERIFY(
                patchImg
                    .pixelColor(qRound((washi::config::kShadowGutter - 2) * d), qRound(64 * d))
                    .alpha() > 0);
            QCOMPARE(patchImg.pixelColor(qRound(64 * d), qRound(64 * d)).alpha(), 0);

            const auto listPatch = washi::shadow::roundedShadowPatch(dpr, 10, 2, 100, 10, 8);
            verifyZeroOuterPerimeter(listPatch.pixmap.toImage());

            const auto &circleProf = washi::config::kShadowCircle;
            const QPixmap circlePm = washi::shadow::circleShadowPixmap(
                dpr,
                washi::config::kCollapsedCircleDiameter,
                washi::config::kShadowGutter,
                circleProf.blur,
                circleProf.offsetY,
                circleProf.alpha);
            verifyZeroOuterPerimeter(circlePm.toImage());
        }

        QImage canvas(200, 200, QImage::Format_ARGB32_Premultiplied);
        canvas.fill(Qt::transparent);
        QPainter p(&canvas);
        washi::shadow::paintRoundedShadow(
            p,
            QRect(20, 20, 160, 160),
            1.0,
            bodyProf.blur,
            bodyProf.offsetY,
            bodyProf.alpha,
            washi::config::kShadowGutter,
            8);
        washi::shadow::paintCircleShadow(
            p,
            QRect(50, 50, 48, 48),
            1.0,
            48,
            washi::config::kShadowGutter,
            14,
            3,
            130);
        p.end();
    }

    void decoratorManagerAndWidget() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        qputenv("XDG_DATA_HOME", tmp.path().toUtf8());
        qputenv("XDG_CACHE_HOME", QDir(tmp.path()).filePath(QStringLiteral("cache")).toUtf8());
        washi::initializeApplication(
            *qGuiApp,
            QStringLiteral("washi"),
            QStringLiteral("washi-dec-test"),
            QStringLiteral("Washi Dec Test"),
            QStringLiteral("washi-dec-test"));
        washi::NoteDecorator::clearCachesForTest();

        QCOMPARE(washi::decorators::getBuiltinDecorators().size(), 5);
        QVERIFY(washi::decorators::getDecoratorImagePath(QStringLiteral("bonsai")).startsWith(QStringLiteral(":/")));
        QVERIFY(washi::decorators::getDecoratorImagePath(QStringLiteral("vases")).isEmpty());
        QVERIFY(washi::decorators::getDecoratorImagePath(QStringLiteral("none")).isEmpty());

        // Import small custom PNG (preserved at original 32x32 resolution)
        const QString srcPng = QDir(tmp.path()).filePath(QStringLiteral("custom_pic.png"));
        QImage custom(32, 32, QImage::Format_ARGB32);
        custom.fill(Qt::blue);
        QVERIFY(custom.save(srcPng));

        const auto customId = washi::decorators::importCustomDecorator(srcPng);
        QVERIFY(customId.has_value());
        QVERIFY(customId->startsWith(QStringLiteral("custom:")));
        QCOMPARE(washi::decorators::listCustomDecorators().size(), 1);
        const QString storedSmallPath = washi::decorators::getDecoratorImagePath(*customId);
        QCOMPARE(QImageReader(storedSmallPath).size(), QSize(32, 32));

        washi::NoteDecorator dec(nullptr, *customId, 0.85, true, false, true);
        QVERIFY(!dec.isImageLoaded());
        QVERIFY(dec.aspectRatio() > 0.9);
        QVERIFY(dec.isImageLoaded());
        QVERIFY(dec.hasImage());
        dec.resize(48, 48);
        dec.grab();

        QVERIFY(washi::decorators::deleteCustomDecorator(*customId));
        QCOMPARE(washi::decorators::listCustomDecorators().size(), 0);

        // Import oversized custom PNG (downscaled at import time to <= kMaxDecoratorCachePx)
        const QString bigSrcPng = QDir(tmp.path()).filePath(QStringLiteral("huge_art.png"));
        QImage bigImg(1600, 1200, QImage::Format_ARGB32);
        bigImg.fill(Qt::red);
        QVERIFY(bigImg.save(bigSrcPng));

        const auto bigId = washi::decorators::importCustomDecorator(bigSrcPng);
        QVERIFY(bigId.has_value());
        const QString storedBigPath = washi::decorators::getDecoratorImagePath(*bigId);
        constexpr int expectedScaledHeight = (washi::decorators::kMaxDecoratorCachePx * 3) / 4;
        QCOMPARE(
            QImageReader(storedBigPath).size(),
            QSize(washi::decorators::kMaxDecoratorCachePx, expectedScaledHeight));
        QVERIFY(washi::decorators::deleteCustomDecorator(*bigId));

        // Pre-existing legacy oversized PNG in decorators/ creates a disk cache on first load
        // without altering the original file, serves cache hits, and is purged on delete.
        const QString legacyFile = QStringLiteral("legacy_huge_123.png");
        const QString legacyId = QString::fromLatin1(washi::decorators::kCustomPrefix) + legacyFile;
        const QString legacyPath =
            QDir(washi::decorators::getCustomDecoratorsDir()).filePath(legacyFile);
        QVERIFY(bigImg.save(legacyPath));
        const QString cachePath = washi::decorators::cachedScaledDecoratorPath(legacyPath);
        QVERIFY(!cachePath.isEmpty());
        QVERIFY(!QFileInfo::exists(cachePath));

        washi::NoteDecorator::clearCachesForTest();
        washi::NoteDecorator legacyDec(nullptr, legacyId, 0.85, false, false, true);
        QVERIFY(legacyDec.aspectRatio() > 1.32 && legacyDec.aspectRatio() < 1.34);
        QVERIFY(legacyDec.hasImage());
        QVERIFY(QFileInfo::exists(cachePath));
        QCOMPARE(
            QImageReader(cachePath).size(),
            QSize(washi::decorators::kMaxDecoratorCachePx, expectedScaledHeight));
        QCOMPARE(QImageReader(legacyPath).size(), QSize(1600, 1200));

        washi::NoteDecorator::clearCachesForTest();
        double hitAr = 0.0;
        const QImage cachedHit = washi::decorators::loadScaledDecoratorImage(
            legacyPath, washi::decorators::kMaxDecoratorCachePx, &hitAr);
        QCOMPARE(
            cachedHit.size(),
            QSize(washi::decorators::kMaxDecoratorCachePx, expectedScaledHeight));
        QVERIFY(hitAr > 1.32 && hitAr < 1.34);

        // Snap-revision-stable custom cache key: two different XDG_DATA_HOME roots
        // with the same file name, size, and mtime hash to the same cache filename.
        const QDateTime legacyMtime = QFileInfo(legacyPath).lastModified();
        const QByteArray savedDataHome = qgetenv("XDG_DATA_HOME");
        const QString revBData = QDir(tmp.path()).filePath(QStringLiteral("data_rev_b"));
        qputenv("XDG_DATA_HOME", revBData.toUtf8());
        const QString revBPath =
            QDir(washi::decorators::getCustomDecoratorsDir()).filePath(legacyFile);
        QVERIFY(QFile::copy(legacyPath, revBPath));
        {
            QFile revBFile(revBPath);
            QVERIFY(revBFile.open(QIODevice::ReadWrite));
            QVERIFY(revBFile.setFileTime(legacyMtime, QFileDevice::FileModificationTime));
            revBFile.close();
        }
        const QString revBCachePath = washi::decorators::cachedScaledDecoratorPath(revBPath);
        qputenv("XDG_DATA_HOME", savedDataHome);
        QCOMPARE(QFileInfo(revBCachePath).fileName(), QFileInfo(cachePath).fileName());

        // Eviction clears in-memory source cache immediately; deleting removes file,
        // matching cache file, and any orphaned .png entries in CacheLocation/decorators.
        washi::NoteDecorator flippedDec(nullptr, legacyId, 0.85, true, false, true);
        flippedDec.resize(48, 48);
        flippedDec.grab();
        QVERIFY(!washi::NoteDecorator::cachedSourceImage(legacyPath).isNull());
        washi::NoteDecorator::evictFromCache(legacyPath);
        QVERIFY(washi::NoteDecorator::cachedSourceImage(legacyPath).isNull());

        const QString orphanPath =
            QDir(washi::decorators::getDecoratorCacheDir()).filePath(QStringLiteral("orphan.png"));
        {
            QFile orphan(orphanPath);
            QVERIFY(orphan.open(QIODevice::WriteOnly));
            orphan.write("orphan");
        }
        QVERIFY(QFileInfo::exists(orphanPath));

        QVERIFY(washi::decorators::deleteCustomDecorator(legacyId));
        QVERIFY(!QFileInfo::exists(legacyPath));
        QVERIFY(!QFileInfo::exists(cachePath));
        QVERIFY(!QFileInfo::exists(orphanPath));
        washi::NoteDecorator::clearCachesForTest();
    }

    void weakDecoratorCachesAndScaledByteBudget() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        qputenv("XDG_DATA_HOME", tmp.path().toUtf8());
        qputenv("XDG_CACHE_HOME", QDir(tmp.path()).filePath(QStringLiteral("cache")).toUtf8());
        washi::initializeApplication(
            *qGuiApp,
            QStringLiteral("washi"),
            QStringLiteral("washi-dec-weak-test"),
            QStringLiteral("Washi Dec Weak Test"),
            QStringLiteral("washi-dec-weak-test"));
        washi::NoteDecorator::clearCachesForTest();

        auto makeSticker = [&](const QString &name, Qt::GlobalColor color)
            -> std::optional<QString> {
            const QString src = QDir(tmp.path()).filePath(name);
            QImage img(120, 120, QImage::Format_ARGB32);
            img.fill(color);
            if (!img.save(src)) {
                return std::nullopt;
            }
            return washi::decorators::importCustomDecorator(src);
        };

        const auto idA = makeSticker(QStringLiteral("sticker_a.png"), Qt::blue);
        const auto idB = makeSticker(QStringLiteral("sticker_b.png"), Qt::green);
        QVERIFY(idA.has_value() && idB.has_value());
        const QString pathA = washi::decorators::getDecoratorImagePath(*idA);
        const QString pathB = washi::decorators::getDecoratorImagePath(*idB);
        QVERIFY(!pathA.isEmpty() && !pathB.isEmpty());

        auto dec1 = std::make_unique<washi::NoteDecorator>(nullptr, *idA, 0.85, false, false, false);
        auto dec2 = std::make_unique<washi::NoteDecorator>(nullptr, *idA, 0.85, false, false, false);
        dec1->resize(120, 120);
        dec1->grab();
        dec2->resize(120, 120);
        dec2->grab();

        auto stats = washi::NoteDecorator::cacheStatsForTest();
        QCOMPARE(stats.sourceCount, 1);
        QCOMPARE(stats.flippedCount, 0);

        dec1->setFlip(true, false);
        dec1->grab();
        stats = washi::NoteDecorator::cacheStatsForTest();
        QCOMPARE(stats.flippedCount, 1);

        dec1->setFlip(false, false);
        stats = washi::NoteDecorator::cacheStatsForTest();
        QCOMPARE(stats.flippedCount, 0);

        dec1->setFlip(true, false);
        dec1->grab();
        QCOMPARE(washi::NoteDecorator::cacheStatsForTest().flippedCount, 1);

        // Switching dec1 to sticker B evicts sticker A's flipped cache while dec2 retains A's source.
        dec1->setDecorator(*idB);
        dec1->grab();
        stats = washi::NoteDecorator::cacheStatsForTest();
        QCOMPARE(stats.sourceCount, 2);
        QCOMPARE(stats.flippedCount, 1);

        // Releasing dec2 drops the last reference to sticker A and evicts it immediately.
        dec2.reset();
        stats = washi::NoteDecorator::cacheStatsForTest();
        QCOMPARE(stats.sourceCount, 1);
        QVERIFY(washi::NoteDecorator::cachedSourceImage(pathA).isNull());
        QVERIFY(!washi::NoteDecorator::cachedSourceImage(pathB).isNull());

        // Releasing dec1 clears all weak caches and associated scaled pixmaps.
        dec1.reset();
        stats = washi::NoteDecorator::cacheStatsForTest();
        QCOMPARE(stats.sourceCount, 0);
        QCOMPARE(stats.flippedCount, 0);
        QCOMPARE(stats.scaledCount, 0);
        QCOMPARE(stats.scaledBytes, static_cast<std::size_t>(0));
        QVERIFY(washi::NoteDecorator::cachedSourceImage(pathB).isNull());

        // Verify scaled pixmap LRU enforces the 8 MiB byte budget across repeated resizes.
        auto decCap = std::make_unique<washi::NoteDecorator>(nullptr, *idB, 0.85, false, false, false);
        for (int i = 0; i < 20; ++i) {
            const int sz = 380 + i;
            decCap->resize(sz, sz);
            decCap->grab();
        }
        stats = washi::NoteDecorator::cacheStatsForTest();
        QVERIFY(stats.scaledBytes > 0);
        QVERIFY(stats.scaledBytes <= 8ULL * 1024ULL * 1024ULL);
        QVERIFY(stats.scaledCount < 20);

        decCap.reset();
        washi::NoteDecorator::clearCachesForTest();
    }

    void decoratorDownscalePreservesThinStrokesAndSvgVectors() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        qputenv("XDG_DATA_HOME", tmp.path().toUtf8());
        qputenv("XDG_CACHE_HOME", QDir(tmp.path()).filePath(QStringLiteral("cache")).toUtf8());
        washi::initializeApplication(
            *qGuiApp,
            QStringLiteral("washi"),
            QStringLiteral("washi-dec-quality-test"),
            QStringLiteral("Washi Dec Quality Test"),
            QStringLiteral("washi-dec-quality-test"));
        washi::NoteDecorator::clearCachesForTest();

        // 1. 1 px solid stroke in a 480x480 PNG downscaled 5x to 96x96 must remain continuous.
        const QString linePngPath = QDir(tmp.path()).filePath(QStringLiteral("thin_stroke.png"));
        QImage lineImg(480, 480, QImage::Format_ARGB32);
        lineImg.fill(Qt::transparent);
        for (int x = 20; x < 460; ++x) {
            lineImg.setPixelColor(x, 240, Qt::black);
            lineImg.setPixelColor(x, x, Qt::black);
        }
        QVERIFY(lineImg.save(linePngPath));

        const auto lineId = washi::decorators::importCustomDecorator(linePngPath);
        QVERIFY(lineId.has_value());
        {
            washi::NoteDecorator dec(nullptr, *lineId, 1.0, false, false, false);
            dec.resize(96, 96);
            const QImage rendered = dec.grab().toImage();
            const double dpr = rendered.devicePixelRatio();
            for (int lx = 12; lx <= 84; ++lx) {
                const int px = static_cast<int>(std::llround(lx * dpr));
                int maxAlpha = 0;
                for (int ly = 46; ly <= 50; ++ly) {
                    const int py = static_cast<int>(std::llround(ly * dpr));
                    maxAlpha = std::max(maxAlpha, qAlpha(rendered.pixel(px, py)));
                }
                QVERIFY2(
                    maxAlpha > 0,
                    qPrintable(QStringLiteral("Gap detected in 5x downscaled stroke at x=%1").arg(lx)));
            }
        }
        QVERIFY(washi::decorators::deleteCustomDecorator(*lineId));

        // 2. Vector SVG sticker renders natively, preserves aspect ratio, supports flip, and evicts cleanly.
        const QString svgSrcPath = QDir(tmp.path()).filePath(QStringLiteral("vector_art.svg"));
        {
            QFile f(svgSrcPath);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(
                "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 200 100\">"
                "<rect x=\"10\" y=\"48\" width=\"180\" height=\"4\" fill=\"#000000\"/>"
                "<rect x=\"160\" y=\"10\" width=\"20\" height=\"20\" fill=\"#ff0000\"/>"
                "</svg>");
        }
        const auto svgId = washi::decorators::importCustomDecorator(svgSrcPath);
        QVERIFY(svgId.has_value());
        {
            washi::NoteDecorator svgDec(nullptr, *svgId, 1.0, false, false, false);
            QVERIFY(svgDec.hasImage());
            QVERIFY(std::abs(svgDec.aspectRatio() - 2.0) < 0.01);
            svgDec.resize(80, 40);

            const QImage normalRender = svgDec.grab().toImage();
            const double dpr = normalRender.devicePixelRatio();
            for (int lx = 10; lx <= 70; ++lx) {
                const int px = static_cast<int>(std::llround(lx * dpr));
                int maxAlpha = 0;
                for (int ly = 18; ly <= 22; ++ly) {
                    const int py = static_cast<int>(std::llround(ly * dpr));
                    maxAlpha = std::max(maxAlpha, qAlpha(normalRender.pixel(px, py)));
                }
                QVERIFY(maxAlpha > 0);
            }
            const QColor rightPatch = normalRender.pixelColor(
                static_cast<int>(std::llround(68 * dpr)),
                static_cast<int>(std::llround(8 * dpr)));
            QVERIFY(rightPatch.alpha() > 200 && rightPatch.red() > 200);

            svgDec.setFlip(true, false);
            const QImage flippedRender = svgDec.grab().toImage();
            const QColor leftPatch = flippedRender.pixelColor(
                static_cast<int>(std::llround(12 * dpr)),
                static_cast<int>(std::llround(8 * dpr)));
            QVERIFY(leftPatch.alpha() > 200 && leftPatch.red() > 200);
        }

        const auto statsAfterDestroy = washi::NoteDecorator::cacheStatsForTest();
        QCOMPARE(statsAfterDestroy.sourceCount, 0);
        QCOMPARE(statsAfterDestroy.scaledCount, 0);
        QCOMPARE(statsAfterDestroy.scaledBytes, static_cast<std::size_t>(0));
        QVERIFY(washi::decorators::deleteCustomDecorator(*svgId));
        washi::NoteDecorator::clearCachesForTest();
    }

    void lanczos3DownscalerPreservesPremulAndSmallStickerCrispness() {
        // 1. Sharp transparent-edge pattern triggers Lanczos side-lobes: premultiplied invariant
        // (R, G, B <= A) must hold on every pixel without clamping artifacts.
        QImage sharpEdge(200, 200, QImage::Format_ARGB32_Premultiplied);
        sharpEdge.fill(Qt::transparent);
        {
            QPainter p(&sharpEdge);
            p.fillRect(40, 40, 120, 120, QColor(255, 64, 32, 255));
            p.fillRect(70, 70, 60, 60, QColor(0, 255, 128, 180));
        }
        const QImage down = washi::utils::downscaleImageLanczos3(sharpEdge, QSize(37, 37));
        QCOMPARE(down.size(), QSize(37, 37));
        QCOMPARE(down.format(), QImage::Format_ARGB32_Premultiplied);
        for (int y = 0; y < down.height(); ++y) {
            const auto *row = reinterpret_cast<const QRgb *>(down.constScanLine(y));
            for (int x = 0; x < down.width(); ++x) {
                const QRgb px = row[x];
                const int a = qAlpha(px);
                QVERIFY(qRed(px) <= a);
                QVERIFY(qGreen(px) <= a);
                QVERIFY(qBlue(px) <= a);
            }
        }

        // 2. Upscale fallback returns exact target dimensions cleanly.
        QImage smallSrc(32, 32, QImage::Format_ARGB32_Premultiplied);
        smallSrc.fill(QColor(100, 150, 200, 255));
        const QImage up = washi::utils::downscaleImageLanczos3(smallSrc, QSize(64, 64));
        QCOMPARE(up.size(), QSize(64, 64));

        // 3. Sub-Nyquist stripes downscaled 8x (512->64, 24px period = ~0.33 cycles/px) retain
        // full black/white contrast without blurring away fine sticker detail.
        QImage stripes(512, 512, QImage::Format_ARGB32_Premultiplied);
        stripes.fill(Qt::white);
        {
            QPainter p(&stripes);
            for (int x = 0; x < 512; x += 24) {
                p.fillRect(x, 0, 12, 512, Qt::black);
            }
        }
        const QImage lanczosStripes = washi::utils::downscaleImageLanczos3(stripes, QSize(64, 64));
        auto horizontalSpread = [](const QImage &img) {
            int minLum = 255;
            int maxLum = 0;
            for (int x = 16; x < 48; ++x) {
                const int lum = qGray(img.pixel(x, 32));
                minLum = std::min(minLum, lum);
                maxLum = std::max(maxLum, lum);
            }
            return maxLum - minLum;
        };
        const int lanczosSpread = horizontalSpread(lanczosStripes);
        QVERIFY2(
            lanczosSpread >= 240,
            qPrintable(QStringLiteral("Expected crisp sub-Nyquist spread >= 240, got %1")
                           .arg(lanczosSpread)));

        // 4. Small raster & tiny SVG stickers (< 48 px) render continuously via Lanczos-3.
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        qputenv("XDG_DATA_HOME", tmp.path().toUtf8());
        qputenv("XDG_CACHE_HOME", QDir(tmp.path()).filePath(QStringLiteral("cache")).toUtf8());
        washi::initializeApplication(
            *qGuiApp,
            QStringLiteral("washi"),
            QStringLiteral("washi-dec-small-test"),
            QStringLiteral("Washi Dec Small Test"),
            QStringLiteral("washi-dec-small-test"));
        washi::NoteDecorator::clearCachesForTest();

        const QString tinyRasterPath = QDir(tmp.path()).filePath(QStringLiteral("tiny_raster.png"));
        QImage rasterSrc(440, 440, QImage::Format_ARGB32);
        rasterSrc.fill(Qt::transparent);
        {
            QPainter p(&rasterSrc);
            p.setPen(QPen(Qt::black, 4));
            p.drawLine(40, 220, 400, 220);
        }
        QVERIFY(rasterSrc.save(tinyRasterPath));
        const auto rasterId = washi::decorators::importCustomDecorator(tinyRasterPath);
        QVERIFY(rasterId.has_value());
        {
            washi::NoteDecorator dec(nullptr, *rasterId, 1.0, false, false, false);
            dec.resize(44, 44);
            const QImage rendered = dec.grab().toImage();
            const double dpr = rendered.devicePixelRatio();
            for (int lx = 8; lx <= 36; ++lx) {
                const int px = static_cast<int>(std::llround(lx * dpr));
                int maxA = 0;
                for (int ly = 20; ly <= 24; ++ly) {
                    maxA = std::max(maxA, qAlpha(rendered.pixel(px, static_cast<int>(std::llround(ly * dpr)))));
                }
                QVERIFY(maxA > 0);
            }
        }
        QVERIFY(washi::decorators::deleteCustomDecorator(*rasterId));

        const QString tinySvgPath = QDir(tmp.path()).filePath(QStringLiteral("tiny_svg.svg"));
        {
            QFile f(tinySvgPath);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(
                "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 64 32\">"
                "<rect x=\"4\" y=\"13\" width=\"56\" height=\"6\" fill=\"#222222\"/>"
                "</svg>");
        }
        const auto svgId = washi::decorators::importCustomDecorator(tinySvgPath);
        QVERIFY(svgId.has_value());
        {
            washi::NoteDecorator svgDec(nullptr, *svgId, 1.0, false, false, false);
            svgDec.resize(32, 16);
            const QImage rendered = svgDec.grab().toImage();
            const double dpr = rendered.devicePixelRatio();
            for (int lx = 4; lx <= 28; ++lx) {
                const int px = static_cast<int>(std::llround(lx * dpr));
                int maxA = 0;
                for (int ly = 6; ly <= 10; ++ly) {
                    maxA = std::max(maxA, qAlpha(rendered.pixel(px, static_cast<int>(std::llround(ly * dpr)))));
                }
                QVERIFY(maxA > 0);
            }
        }
        QVERIFY(washi::decorators::deleteCustomDecorator(*svgId));
        washi::NoteDecorator::clearCachesForTest();
    }

    void decoratorLiveResizePreviewsFastThenSettlesToLanczos3() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        qputenv("XDG_DATA_HOME", tmp.path().toUtf8());
        qputenv("XDG_CACHE_HOME", QDir(tmp.path()).filePath(QStringLiteral("cache")).toUtf8());
        washi::initializeApplication(
            *qGuiApp,
            QStringLiteral("washi"),
            QStringLiteral("washi-dec-liveresize-test"),
            QStringLiteral("Washi Dec LiveResize Test"),
            QStringLiteral("washi-dec-liveresize-test"));
        washi::NoteDecorator::clearCachesForTest();

        const QString rasterPath = QDir(tmp.path()).filePath(QStringLiteral("live_raster.png"));
        QImage rasterSrc(512, 512, QImage::Format_ARGB32);
        rasterSrc.fill(Qt::transparent);
        {
            QPainter p(&rasterSrc);
            p.fillRect(32, 236, 448, 40, Qt::black);
        }
        QVERIFY(rasterSrc.save(rasterPath));
        const auto rasterId = washi::decorators::importCustomDecorator(rasterPath);
        QVERIFY(rasterId.has_value());

        const QString svgPath = QDir(tmp.path()).filePath(QStringLiteral("live_vector.svg"));
        {
            QFile f(svgPath);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(
                "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 64 32\">"
                "<rect x=\"4\" y=\"11\" width=\"56\" height=\"10\" fill=\"#222222\"/>"
                "</svg>");
        }
        const auto svgId = washi::decorators::importCustomDecorator(svgPath);
        QVERIFY(svgId.has_value());

        {
            washi::NoteDecorator dec(nullptr, *rasterId, 1.0, false, false, false);
            dec.resize(120, 120);
            dec.show();
            QApplication::processEvents();
            dec.grab();

            QVERIFY(!dec.isLiveResizePreview());
            QCOMPARE(washi::NoteDecorator::cacheStatsForTest().scaledCount, 1);

            // Rapid resizes with no-op same-ID setDecorator must stay in fast preview
            // and never pollute the Lanczos-3 scaled cache.
            dec.setDecorator(*rasterId);
            QImage previewImg;
            for (int sz : {140, 160, 180, 200}) {
                dec.resize(sz, sz);
                previewImg = dec.grab().toImage();
            }
            QVERIFY(dec.isLiveResizePreview());
            QCOMPARE(washi::NoteDecorator::cacheStatsForTest().scaledCount, 1);

            const double dpr = previewImg.devicePixelRatio();
            const int midPy = static_cast<int>(std::llround(100 * dpr));
            int rasterInk = 0;
            for (int lx = 40; lx <= 160; lx += 8) {
                const int px = static_cast<int>(std::llround(lx * dpr));
                if (qAlpha(previewImg.pixel(px, midPy)) > 0) {
                    ++rasterInk;
                }
            }
            QVERIFY(rasterInk >= 14);

            // After settle timeout, dec renders final size with Lanczos-3 and caches it.
            QTRY_VERIFY(!dec.isLiveResizePreview());
            QApplication::processEvents();
            dec.grab();
            QCOMPARE(washi::NoteDecorator::cacheStatsForTest().scaledCount, 2);

            // Switching sticker bypasses live-resize delay cleanly.
            dec.setDecorator(*svgId);
            dec.resize(80, 40);
            dec.grab();
            QVERIFY(!dec.isLiveResizePreview());
            const int svgBaseCount = washi::NoteDecorator::cacheStatsForTest().scaledCount;

            // SVG live-resize previews directly without caching intermediate sizes.
            dec.resize(100, 50);
            dec.grab();
            dec.resize(120, 60);
            const QImage svgPreview = dec.grab().toImage();
            QVERIFY(dec.isLiveResizePreview());
            QCOMPARE(washi::NoteDecorator::cacheStatsForTest().scaledCount, svgBaseCount);

            const double svgDpr = svgPreview.devicePixelRatio();
            const int svgMidPy = static_cast<int>(std::llround(30 * svgDpr));
            int svgInk = 0;
            for (int lx = 20; lx <= 100; lx += 8) {
                const int px = static_cast<int>(std::llround(lx * svgDpr));
                if (qAlpha(svgPreview.pixel(px, svgMidPy)) > 0) {
                    ++svgInk;
                }
            }
            QVERIFY(svgInk >= 10);

            QTRY_VERIFY(!dec.isLiveResizePreview());
            QApplication::processEvents();
            dec.grab();
            QCOMPARE(washi::NoteDecorator::cacheStatsForTest().scaledCount, svgBaseCount + 1);

            // Hiding cancels active live-resize preview immediately.
            dec.resize(90, 45);
            QVERIFY(dec.isLiveResizePreview());
            dec.hide();
            QVERIFY(!dec.isLiveResizePreview());
        }

        QVERIFY(washi::decorators::deleteCustomDecorator(*rasterId));
        QVERIFY(washi::decorators::deleteCustomDecorator(*svgId));
        washi::NoteDecorator::clearCachesForTest();
    }

    void filePickerPreviewHelper() {
        QCOMPARE(washi::file_picker::formatFileSize(500), QStringLiteral("500 B"));
        QCOMPARE(washi::file_picker::formatFileSize(2048), QStringLiteral("2.0 KB"));

        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString imgPath = QDir(tmp.path()).filePath(QStringLiteral("sample.png"));
        QImage sample(40, 20, QImage::Format_ARGB32);
        sample.fill(Qt::green);
        QVERIFY(sample.save(imgPath));

        const auto [pm, meta] = washi::file_picker::loadPreviewPixmap(imgPath, 192, 1.0);
        QVERIFY(!pm.isNull());
        QVERIFY(meta.contains(QStringLiteral("40 × 20 px")));
    }

    void decoratorThumbnailDiskCacheAndPruning() {
        const QByteArray savedDataHome = qgetenv("XDG_DATA_HOME");
        const QByteArray savedCacheHome = qgetenv("XDG_CACHE_HOME");
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        qputenv("XDG_DATA_HOME", QDir(tmp.path()).filePath(QStringLiteral("data")).toUtf8());
        qputenv("XDG_CACHE_HOME", QDir(tmp.path()).filePath(QStringLiteral("cache")).toUtf8());
        washi::initializeApplication(
            *qGuiApp,
            QStringLiteral("washi"),
            QStringLiteral("washi"),
            QStringLiteral("Washi"),
            QStringLiteral("io.github.atrtuun.washi"));

        QImage srcImg(240, 180, QImage::Format_ARGB32);
        srcImg.fill(QColor(32, 140, 210));
        const QString srcPng = QDir(tmp.path()).filePath(QStringLiteral("thumb_src.png"));
        QVERIFY(srcImg.save(srcPng));

        const std::optional<QString> customId =
            washi::decorators::importCustomDecorator(srcPng);
        QVERIFY(customId.has_value());
        const QString storedPath = washi::decorators::getDecoratorImagePath(*customId);
        QVERIFY(!storedPath.isEmpty());

        const QString svgPath = QDir(tmp.path()).filePath(QStringLiteral("vec.svg"));
        QVERIFY(washi::decorators::cachedDecoratorThumbnailPath(svgPath, 56).isEmpty());

        const QString thumb56 =
            washi::decorators::cachedDecoratorThumbnailPath(storedPath, 56);
        const QString thumb112 =
            washi::decorators::cachedDecoratorThumbnailPath(storedPath, 112);
        QVERIFY(!thumb56.isEmpty());
        QVERIFY(!thumb112.isEmpty());
        QVERIFY(thumb56 != thumb112);
        QVERIFY(thumb56.startsWith(washi::decorators::getDecoratorThumbnailCacheDir()));
        QVERIFY(thumb56.endsWith(QStringLiteral("_56.png")));
        QVERIFY(thumb112.endsWith(QStringLiteral("_112.png")));

        const QImage loaded56 = washi::decorators::loadDecoratorThumbnailImage(storedPath, 56);
        const QImage loaded112 = washi::decorators::loadDecoratorThumbnailImage(storedPath, 112);
        QCOMPARE(loaded56.size(), QSize(56, 42));
        QCOMPARE(loaded112.size(), QSize(112, 84));
        QVERIFY(QFileInfo::exists(thumb56));
        QVERIFY(QFileInfo::exists(thumb112));
        QCOMPARE(QImageReader(thumb56).size(), QSize(56, 42));
        QCOMPARE(QImageReader(thumb112).size(), QSize(112, 84));

        // Warm disk hit returns identical image size even without cachedSourceHint.
        const QImage warm56 = washi::decorators::loadDecoratorThumbnailImage(storedPath, 56);
        QCOMPARE(warm56.size(), QSize(56, 42));

        // Snap-revision stability: same custom file in another XDG_DATA_HOME produces same cache filename.
        const QDateTime origMtime = QFileInfo(storedPath).lastModified();
        const QString customFileName = QFileInfo(storedPath).fileName();
        qputenv("XDG_DATA_HOME", QDir(tmp.path()).filePath(QStringLiteral("data_rev_b")).toUtf8());
        const QString revBPath =
            QDir(washi::decorators::getCustomDecoratorsDir()).filePath(customFileName);
        QVERIFY(QFile::copy(storedPath, revBPath));
        {
            QFile revBFile(revBPath);
            QVERIFY(revBFile.open(QIODevice::ReadWrite));
            QVERIFY(revBFile.setFileTime(origMtime, QFileDevice::FileModificationTime));
            revBFile.close();
        }
        const QString revBThumb56 =
            washi::decorators::cachedDecoratorThumbnailPath(revBPath, 56);
        qputenv("XDG_DATA_HOME", QDir(tmp.path()).filePath(QStringLiteral("data")).toUtf8());
        QCOMPARE(QFileInfo(revBThumb56).fileName(), QFileInfo(thumb56).fileName());

        // Built-in thumbnail survives custom deletion while orphans & deleted custom thumbnails are purged.
        const QString builtinPath =
            washi::decorators::getDecoratorImagePath(QStringLiteral("bonsai"));
        QVERIFY(!builtinPath.isEmpty());
        const QString builtinThumbPath =
            washi::decorators::cachedDecoratorThumbnailPath(builtinPath, 56);
        QVERIFY(!builtinThumbPath.isEmpty());
        const QImage builtinThumb =
            washi::decorators::loadDecoratorThumbnailImage(builtinPath, 56);
        QVERIFY(!builtinThumb.isNull());
        QVERIFY(QFileInfo::exists(builtinThumbPath));

        const QString orphanThumb = QDir(washi::decorators::getDecoratorThumbnailCacheDir())
                                        .filePath(QStringLiteral("orphan_56.png"));
        {
            QFile f(orphanThumb);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("orphan");
        }
        QVERIFY(QFileInfo::exists(orphanThumb));

        QVERIFY(washi::decorators::deleteCustomDecorator(*customId));
        QVERIFY(!QFileInfo::exists(thumb56));
        QVERIFY(!QFileInfo::exists(thumb112));
        QVERIFY(!QFileInfo::exists(orphanThumb));
        QVERIFY(QFileInfo::exists(builtinThumbPath));

        if (savedDataHome.isNull()) {
            qunsetenv("XDG_DATA_HOME");
        } else {
            qputenv("XDG_DATA_HOME", savedDataHome);
        }
        if (savedCacheHome.isNull()) {
            qunsetenv("XDG_CACHE_HOME");
        } else {
            qputenv("XDG_CACHE_HOME", savedCacheHome);
        }
    }
};

QTEST_MAIN(ThemeUtilsShadowTest)
#include "test_theme_utils_shadow.moc"
