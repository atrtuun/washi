#include <QAction>
#include <QApplication>
#include <QContextMenuEvent>
#include <QImage>
#include <QPixmap>
#include <QTimer>
#include <QtTest>

#include "collapsed_circle.h"
#include "config.h"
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
        QCOMPARE(circle.iconColor(), QColor(QStringLiteral("#555555")));

        circle.applyTheme(washi::utils::getTheme(QStringLiteral("charcoal")));
        QCOMPARE(circle.iconColor(), QColor(QStringLiteral("#cccccc")));

        const QImage thin = washi::utils::iconPixmap(
                                QStringLiteral("minimize"),
                                QStringLiteral("#555555"),
                                washi::kCircleIconPx,
                                washi::kCircleIconStrokeWidth)
                                .toImage();
        const QImage thick = washi::utils::iconPixmap(
                                 QStringLiteral("minimize"),
                                 QStringLiteral("#555555"),
                                 washi::kCircleIconPx,
                                 0.0)
                                 .toImage();

        auto countInkPixels = [](const QImage &img) {
            int count = 0;
            for (int y = 0; y < img.height(); ++y) {
                for (int x = 0; x < img.width(); ++x) {
                    if (qAlpha(img.pixel(x, y)) > 64) {
                        ++count;
                    }
                }
            }
            return count;
        };

        const int thinCount = countInkPixels(thin);
        const int thickCount = countInkPixels(thick);
        QVERIFY(thinCount > 0);
        QVERIFY2(
            thinCount < thickCount,
            qPrintable(QStringLiteral("thin=%1 thick=%2").arg(thinCount).arg(thickCount)));
    }
};

QTEST_MAIN(CollapsedCircleTest)
#include "test_collapsed_circle.moc"
