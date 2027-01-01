#include <QAction>
#include <QApplication>
#include <QContextMenuEvent>
#include <QImage>
#include <QPainter>
#include <QPixmap>
#include <QTimer>
#include <QtTest>

#include <algorithm>
#include <cmath>

#include "collapsed_circle.h"
#include "config.h"
#include "theme.h"
#include "utils.h"
#include "widgets.h"

class CollapsedCircleTest : public QObject {
    Q_OBJECT

private slots:
    void circleWindowSizeAndMenuPositionClamping() {
        const QSize sz = washi::circleWindowSize();
        const int expected =
            washi::config::kCollapsedCircleDiameter + 2 * washi::config::kShadowGutter;
        QCOMPARE(sz, QSize(expected, expected));

        const QRect avail(0, 0, 800, 600);
        const QPoint posBottomRight =
            washi::circleContextMenuPos(QRect(710, 520, 72, 72), QSize(180, 120), avail);
        QVERIFY(posBottomRight.x() >= avail.left() + washi::config::kMenuEdgeMarginPx);
        QVERIFY(posBottomRight.y() >= avail.top() + washi::config::kMenuEdgeMarginPx);
        QVERIFY(
            posBottomRight.x() + 180 <= avail.right() + 1 - washi::config::kMenuEdgeMarginPx);
        QVERIFY(
            posBottomRight.y() + 120 <= avail.bottom() + 1 - washi::config::kMenuEdgeMarginPx);
    }

    void collapsedCircleTransitionsAndMetrics() {
        washi::CollapsedCircle circle;
        circle.applyTheme(washi::utils::getTheme(QStringLiteral("blue")));
        circle.setNoteTitle(QStringLiteral("Shopping List"));
        QCOMPARE(circle.noteTitle(), QStringLiteral("Shopping List"));
        QVERIFY(circle.toolTip().contains(QStringLiteral("Shopping List")));

        circle.setCollapsed(true);
        circle.setNoteFocused(true);
        circle.setStateLevelImmediate(0.0);
        QCOMPARE(circle.currentFillAlpha(), washi::config::kCollapsedCircleIdleAlpha);
        QCOMPARE(circle.currentCircleScale(), washi::config::kCollapsedCircleIdleScale);

        circle.setCollapsed(false);
        circle.setNoteFocused(false);
        QCOMPARE(circle.currentFillAlpha(), washi::config::kCollapsedCircleUnfocusedAlpha);
        circle.setCollapsed(true);

        circle.setNoteFocused(true);
        circle.setStateLevelImmediate(1.0);
        QCOMPARE(circle.currentFillAlpha(), washi::config::kCollapsedCircleHoverAlpha);
        QCOMPARE(circle.currentCircleScale(), washi::config::kCollapsedCircleHoverScale);

        circle.setStateLevelImmediate(2.0);
        QCOMPARE(circle.currentFillAlpha(), washi::config::kCollapsedCirclePressedAlpha);
        QCOMPARE(circle.currentCircleScale(), washi::config::kCollapsedCirclePressedScale);

        circle.setPinned(true);
        QVERIFY(circle.isPinned());
        QVERIFY(circle.contextMenu() == nullptr);
        QTimer::singleShot(10, &circle, [&]() {
            if (auto *m = circle.contextMenu()) {
                m->close();
            }
        });
        QContextMenuEvent ctxEvt(QContextMenuEvent::Mouse, circle.rect().center(), circle.rect().center());
        QCoreApplication::sendEvent(&circle, &ctxEvt);
        QVERIFY(circle.contextMenu() != nullptr);
        QVERIFY(circle.contextMenu()->actions().size() >= 3);
    }

    void collapsedCircleWindowBasicLifecycle() {
        washi::CollapsedCircleWindow win;
        QCOMPARE(win.size(), washi::circleWindowSize());
        QVERIFY(win.circle() != nullptr);
        win.armKeyboardFocus();
        win.show();
        QApplication::processEvents();
        QVERIFY(win.isVisible());
        win.hideFromNote();
        QVERIFY(!win.isVisible());
        win.notifyInteractionFinished();
    }

    void circleIconMatchesNoteControlColorAndStrokeWeight() {
        washi::CollapsedCircle circle;
        circle.applyTheme(washi::utils::getTheme(QStringLiteral("purple")));
        QCOMPARE(circle.iconColor(), QColor(QStringLiteral("#1a1a1a")));

        circle.applyTheme(washi::utils::getTheme(QStringLiteral("charcoal")));
        QCOMPARE(circle.iconColor(), QColor(QStringLiteral("#f0f0f0")));

        const QImage thin = washi::utils::iconPixmap(
                                QStringLiteral("minimize"),
                                QStringLiteral("#1a1a1a"),
                                washi::kCircleIconPx,
                                washi::kCircleIconStrokeWidth)
                                .toImage();
        const QImage thick = washi::utils::iconPixmap(
                                 QStringLiteral("minimize"),
                                 QStringLiteral("#1a1a1a"),
                                 washi::kCircleIconPx,
                                 0.0)
                                 .toImage();

        auto sumInkAlpha = [](const QImage &img) {
            qint64 total = 0;
            for (int y = 0; y < img.height(); ++y) {
                for (int x = 0; x < img.width(); ++x) {
                    total += static_cast<qint64>(qAlpha(img.pixel(x, y)));
                }
            }
            return total;
        };

        const qint64 thinInk = sumInkAlpha(thin);
        const qint64 thickInk = sumInkAlpha(thick);
        QVERIFY(thinInk > 0);
        QVERIFY2(
            thinInk < thickInk,
            qPrintable(QStringLiteral("thin=%1 thick=%2").arg(thinInk).arg(thickInk)));
    }

    void unfocusedMinimizeIconMaintainsContrastAcrossThemesAndBackgrounds() {
        QVERIFY(
            washi::config::kCollapsedCircleUnfocusedAlpha <
            washi::config::kCollapsedCircleIdleAlpha);
        QVERIFY(
            washi::config::kCollapsedCircleIdleAlpha <
            washi::config::kCollapsedCircleHoverAlpha);
        QVERIFY(
            washi::config::kCollapsedCircleHoverAlpha <
            washi::config::kCollapsedCirclePressedAlpha);

        auto compositeOver = [](const QColor &fg, double alpha, const QColor &bg) {
            return QColor(
                static_cast<int>(std::llround(fg.red() * alpha + bg.red() * (1.0 - alpha))),
                static_cast<int>(std::llround(fg.green() * alpha + bg.green() * (1.0 - alpha))),
                static_cast<int>(std::llround(fg.blue() * alpha + bg.blue() * (1.0 - alpha))));
        };

        const QList<QColor> backgrounds = {
            QColor(QStringLiteral("#1E1E1E")),
            QColor(QStringLiteral("#808080")),
            QColor(QStringLiteral("#FFFFFF")),
        };

        for (const auto &theme : washi::config::themes()) {
            washi::CollapsedCircle circle;
            circle.applyTheme(theme);
            circle.setCollapsed(false);
            circle.setNoteFocused(false);
            circle.setStateLevelImmediate(0.0);

            const QImage grabbed =
                circle.grab().toImage().convertToFormat(QImage::Format_ARGB32_Premultiplied);

            for (const QColor &bg : backgrounds) {
                const QColor surface = compositeOver(
                    QColor(theme.title), washi::config::kCollapsedCircleUnfocusedAlpha, bg);
                const QColor ink = compositeOver(
                    circle.iconColor(),
                    washi::config::kCollapsedCircleUnfocusedIconAlpha,
                    surface);
                const double analyticalCr = washi::theme::contrastRatio(ink, surface);
                QVERIFY2(
                    analyticalCr >= 3.0,
                    qPrintable(QStringLiteral("theme=%1 bg=%2 analyticalCr=%3")
                                   .arg(theme.id, bg.name())
                                   .arg(analyticalCr, 0, 'f', 2)));

                QImage canvas(circle.size(), QImage::Format_ARGB32_Premultiplied);
                canvas.fill(bg);
                {
                    QPainter p(&canvas);
                    p.drawImage(canvas.rect(), grabbed);
                }
                const QColor centerColor = canvas.pixelColor(24, 24);
                double maxContrast = 0.0;
                for (int y = 14; y <= 34; ++y) {
                    for (int x = 14; x <= 34; ++x) {
                        maxContrast = std::max(
                            maxContrast,
                            washi::theme::contrastRatio(canvas.pixelColor(x, y), centerColor));
                    }
                }
                QVERIFY2(
                    maxContrast >= 2.4,
                    qPrintable(QStringLiteral("theme=%1 bg=%2 maxContrast=%3")
                                   .arg(theme.id, bg.name())
                                   .arg(maxContrast, 0, 'f', 2)));
            }
        }
    }
};

QTEST_MAIN(CollapsedCircleTest)
#include "test_collapsed_circle.moc"
