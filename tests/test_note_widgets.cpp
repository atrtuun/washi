#include <QApplication>
#include <QKeyEvent>
#include <QSignalSpy>
#include <QTextEdit>
#include <QtTest>

#include "note_widgets.h"
#include "utils.h"

using namespace washi::note_widgets;

class NoteWidgetsTest : public QObject {
    Q_OBJECT

private slots:
    void titleBarLazyControlsCompactAndFocus() {
        TitleBar bar(nullptr, true, false, true);
        QVERIFY(!bar.controlsBuilt());
        bar.setTitleText(QStringLiteral("Lazy Title"));
        bar.setPinned(true);
        bar.setAutoCollapseHint(true);
        QVERIFY(!bar.controlsBuilt());

        bar.setFocused(true);
        QVERIFY(bar.controlsBuilt());
        QVERIFY(!bar.addBtn()->isHidden());
        QVERIFY(bar.pinBtn()->isChecked());
        if (QApplication::platformName() == QLatin1String("xcb")) {
            QVERIFY(
                bar.pinBtn()->toolTip().contains(QStringLiteral("stay open when switching windows")));
        } else {
            QVERIFY(!bar.pinBtn()->isEnabled());
            QVERIFY(bar.pinBtn()->toolTip().contains(QStringLiteral("Always on top")));
        }

        bar.setCompact(true);
        QVERIFY(bar.isCompact());
        QVERIFY(bar.addBtn()->isHidden());
        QVERIFY(!bar.pinBtn()->isHidden());
        QVERIFY(!bar.optsBtn()->isHidden());
        QVERIFY(!bar.closeBtn()->isHidden());

        bar.setCompact(false);
        bar.setFocused(false);
        QVERIFY(bar.addBtn()->isHidden());
        QVERIFY(bar.closeBtn()->isHidden());
    }

    void editableTitleLabelLazyEditAndCommitCancel() {
        EditableTitleLabel title(nullptr, false, true);
        QVERIFY(title.editWidgetIfCreated() == nullptr);
        title.setText(QStringLiteral("Original"));
        QCOMPARE(title.currentText(), QStringLiteral("Original"));

        QSignalSpy committedSpy(&title, &EditableTitleLabel::committed);
        QVERIFY(title.startEditing());
        QVERIFY(title.editWidgetIfCreated() != nullptr);
        QVERIFY(title.isEditing());

        title.editWidgetIfCreated()->setText(QStringLiteral("Updated Title"));
        title.commitEdit();
        QCOMPARE(committedSpy.count(), 1);
        QCOMPARE(committedSpy.at(0).at(0).toString(), QStringLiteral("Updated Title"));
        QVERIFY(!title.isEditing());

        // Escape cancels edit without committing
        QVERIFY(title.startEditing());
        title.editWidgetIfCreated()->setText(QStringLiteral("Should Revert"));
        QTest::keyClick(title.editWidgetIfCreated(), Qt::Key_Escape);
        QVERIFY(!title.isEditing());
        QCOMPARE(committedSpy.count(), 1);

        title.setEditable(false);
        QVERIFY(!title.startEditing());
    }

    void formatBarLazyButtonsAndResize() {
        FormatBar bar(nullptr, true, true);
        QVERIFY(!bar.buttonsBuilt());
        bar.applySize(320);
        bar.applyColors(
            QStringLiteral("#FFF176"),
            QStringLiteral("#757575"),
            false,
            QStringLiteral("#FCEB60"),
            QStringLiteral("#111111"));
        QVERIFY(!bar.buttonsBuilt());

        bar.setVisible(true);
        QVERIFY(bar.buttonsBuilt());
        QVERIFY(bar.boldBtn()->width() >= FormatBar::kMinBtnWidth);
        QVERIFY(bar.checklistBtn()->isCheckable());

        QSignalSpy boldSpy(&bar, &FormatBar::boldClicked);
        bar.boldBtn()->click();
        QCOMPARE(boldSpy.count(), 1);
    }

    void findBarSignalsAndMatchStatus() {
        FindBar bar;
        QSignalSpy querySpy(&bar, &FindBar::queryChanged);
        QSignalSpy nextSpy(&bar, &FindBar::findNextRequested);
        QSignalSpy prevSpy(&bar, &FindBar::findPreviousRequested);
        QSignalSpy closeSpy(&bar, &FindBar::closeRequested);

        bar.setQuery(QStringLiteral("washi"));
        QCOMPARE(bar.query(), QStringLiteral("washi"));
        QCOMPARE(querySpy.count(), 1);

        bar.setMatchStatus(2, 5, true);
        QCOMPARE(bar.countLabel()->text(), QStringLiteral("2/5"));

        bar.setMatchStatus(0, 0, true);
        QCOMPARE(bar.countLabel()->text(), QStringLiteral("0/0"));

        bar.focusInput(false);
        QTest::keyClick(bar.input(), Qt::Key_Return);
        QCOMPARE(nextSpy.count(), 1);

        QTest::keyClick(bar.input(), Qt::Key_Return, Qt::ShiftModifier);
        QCOMPARE(prevSpy.count(), 1);

        QTest::keyClick(bar.input(), Qt::Key_Escape);
        QCOMPARE(closeSpy.count(), 1);
    }

    void optionsPanelDeleteArmingAndScrollOverlay() {
        OptionsPanel panel(QStringLiteral("yellow"), QStringLiteral("vases"), nullptr, false, true);
        QSignalSpy themeSpy(&panel, &OptionsPanel::themeSelected);
        QSignalSpy keepSpy(&panel, &OptionsPanel::keepOnDesktopToggled);
        QSignalSpy delSpy(&panel, &OptionsPanel::deleteRequested);

        emit panel.paletteBar()->themeSelected(QStringLiteral("mint"));
        QCOMPARE(themeSpy.count(), 1);
        QCOMPARE(themeSpy.at(0).at(0).toString(), QStringLiteral("mint"));

        panel.keepOnDesktopBtn()->click();
        QCOMPARE(keepSpy.count(), 1);
        QCOMPARE(keepSpy.at(0).at(0).toBool(), true);

        panel.setDecoratorType(QStringLiteral("none"));
        QCOMPARE(panel.decoratorType(), QStringLiteral("none"));

        QVERIFY(!panel.deleteBtn()->isArmed());
        panel.deleteBtn()->click();
        QVERIFY(panel.deleteBtn()->isArmed());
        QCOMPARE(delSpy.count(), 0);
        panel.deleteBtn()->click();
        QCOMPARE(delSpy.count(), 1);

        QTextEdit editor;
        OverlayScrollBar overlay(&editor, nullptr, true);
        overlay.applyColors(
            QStringLiteral("rgba(0,0,0,0.18)"),
            QStringLiteral("rgba(0,0,0,0.30)"),
            QStringLiteral("rgba(0,0,0,0.40)"));
        overlay.applyColors(
            QStringLiteral("rgba(0,0,0,0.18)"),
            QStringLiteral("rgba(0,0,0,0.30)"),
            QStringLiteral("rgba(0,0,0,0.40)"));
    }

    void iconWithTextGapRendersAtRequestedDpr() {
        const QIcon raw = washi::utils::createTrashIcon(
            QStringLiteral("#ffffff"), 18, QStringLiteral("#e57373"));
        const auto [padded, iconSize] = iconWithTextGap(raw, 18, 6);
        QCOMPARE(iconSize, QSize(24, 18));
        QVERIFY(!padded.isNull());

        const QPixmap pm1x = padded.pixmap(QSize(24, 18), 1.0);
        QCOMPARE(pm1x.size(), QSize(24, 18));
        QCOMPARE(pm1x.devicePixelRatio(), 1.0);
        const QImage img1x = pm1x.toImage();
        bool hasIconInk = false;
        for (int y = 0; y < img1x.height(); ++y) {
            for (int x = 0; x < 18; ++x) {
                if (qAlpha(img1x.pixel(x, y)) > 0) {
                    hasIconInk = true;
                }
            }
            for (int x = 18; x < 24; ++x) {
                QCOMPARE(qAlpha(img1x.pixel(x, y)), 0);
            }
        }
        QVERIFY(hasIconInk);

        const QPixmap pm2x = padded.pixmap(QSize(24, 18), 2.0);
        QCOMPARE(pm2x.size(), QSize(48, 36));
        QCOMPARE(pm2x.devicePixelRatio(), 2.0);
        const QImage img2x = pm2x.toImage();
        bool hasIconInk2x = false;
        for (int y = 0; y < img2x.height(); ++y) {
            for (int x = 0; x < 36; ++x) {
                if (qAlpha(img2x.pixel(x, y)) > 0) {
                    hasIconInk2x = true;
                }
            }
            for (int x = 36; x < 48; ++x) {
                QCOMPARE(qAlpha(img2x.pixel(x, y)), 0);
            }
        }
        QVERIFY(hasIconInk2x);

        const QImage activeImg =
            padded.pixmap(QSize(24, 18), 1.0, QIcon::Active, QIcon::Off).toImage();
        QVERIFY(activeImg != img1x);
    }
};

QTEST_MAIN(NoteWidgetsTest)
#include "test_note_widgets.moc"
