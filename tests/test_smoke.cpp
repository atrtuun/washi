#include <QDir>
#include <QFile>
#include <QImage>
#include <QSvgRenderer>
#include <QtTest>

#include "qt_compat.h"
#include "version.h"

class SmokeTest : public QObject {
    Q_OBJECT

private slots:
    void versionMatchesProject() {
        QCOMPARE(QString::fromUtf8(washi::kVersion), QStringLiteral("1.0.0"));
    }

    void embeddedAssetsPresent() {
        const QStringList expectedAssets = {
            QStringLiteral(":/washi/assets/app_icon.png"),
            QStringLiteral(":/washi/assets/tray_icon.png"),
            QStringLiteral(":/washi/assets/sticker-bonsai.png"),
            QStringLiteral(":/washi/assets/sticker-checklist.png"),
            QStringLiteral(":/washi/assets/sticker-folder.png"),
            QStringLiteral(":/washi/assets/sticker-sparkle-jar.png"),
            QStringLiteral(":/washi/assets/sticker-megaphone-cat.png"),
        };
        for (const QString &path : expectedAssets) {
            QVERIFY2(QFile::exists(path), qPrintable(path));
            QImage img(path);
            QVERIFY2(!img.isNull(), qPrintable(path));
        }

        const QStringList legacyAssets = {
            QStringLiteral(":/washi/assets/note-decorator-1.png"),
            QStringLiteral(":/washi/assets/note-decorator-2.png"),
            QStringLiteral(":/washi/assets/note-decorator-3.png"),
        };
        for (const QString &path : legacyAssets) {
            QVERIFY2(!QFile::exists(path), qPrintable(path));
        }

        const QString symbolicPath =
            QStringLiteral(":/washi/assets/io.github.atrtuun.washi-symbolic.svg");
        QVERIFY2(QFile::exists(symbolicPath), qPrintable(symbolicPath));
        QSvgRenderer symbolicSvg(symbolicPath);
        QVERIFY(symbolicSvg.isValid());

        const QDir iconsDir(QStringLiteral(":/washi/assets/icons"));
        const QStringList icons = iconsDir.entryList({QStringLiteral("*.svg")}, QDir::Files);
        QCOMPARE(icons.size(), 46);
    }

    void compatHelpersCompileAndRun() {
        QPalette pal;
        washi::compat::setPaletteAccentColor(pal, QColor("#4CAF50"));
        QImage img(4, 4, QImage::Format_ARGB32);
        img.fill(Qt::red);
        QImage flipped = washi::compat::mirrorImage(img, true, false);
        QCOMPARE(flipped.size(), img.size());
        QEvent ev(QEvent::None);
        QVERIFY(!washi::compat::isDevicePixelRatioChangeEvent(&ev));
        Q_UNUSED(washi::compat::qtPrefersReducedMotion());
    }
};

QTEST_MAIN(SmokeTest)
#include "test_smoke.moc"
