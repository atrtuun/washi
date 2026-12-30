#include <QApplication>
#include <QDir>
#include <QFile>
#include <QLabel>
#include <QPalette>
#include <QPushButton>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QToolTip>
#include <QtTest>

#include <memory>

#include "app_identity.h"
#include "decorator_picker.h"
#include "dialogs.h"
#include "file_picker.h"
#include "note_widgets.h"
#include "note_window.h"
#include "notes_list.h"
#include "storage.h"
#include "text_edit.h"
#include "theme.h"

class StylesheetScopingTest : public QObject {
    Q_OBJECT

private slots:
    void cppSourcesHaveNoUnscopedContainerStylesheets() {
        const QDir srcDir(QStringLiteral(WASHI_SRC_DIR));
        QVERIFY(srcDir.exists());
        const QStringList files =
            srcDir.entryList({QStringLiteral("*.h"), QStringLiteral("*.cpp")}, QDir::Files);
        QVERIFY(!files.isEmpty());

        const QRegularExpression rawBgRe(QStringLiteral(R"(setStyleSheet\([^)]*background\s*:)"));
        const QRegularExpression bareContainerRuleRe(
            QStringLiteral(R"(\b(QWidget|QFrame|QLabel)\s*\{)"));

        for (const QString &fileName : files) {
            QFile f(srcDir.filePath(fileName));
            QVERIFY(f.open(QIODevice::ReadOnly | QIODevice::Text));
            const QString content = QString::fromUtf8(f.readAll());

            // Ensure no QApplication::setStyleSheet anywhere in C++ source
            QVERIFY2(
                !content.contains(QStringLiteral("qApp->setStyleSheet")) &&
                    !content.contains(QStringLiteral("QApplication::setStyleSheet")) &&
                    !content.contains(QStringLiteral("app.setStyleSheet")) &&
                    !content.contains(QStringLiteral("NoteTextEdit#")),
                qPrintable(fileName));

            // Check bare QWidget/QFrame/QLabel rules inside setStyleSheet strings
            int pos = 0;
            while ((pos = content.indexOf(QStringLiteral("setStyleSheet("), pos)) >= 0) {
                const int end = content.indexOf(QStringLiteral(");"), pos);
                if (end < 0) {
                    break;
                }
                const QString chunk = content.mid(pos, end - pos);
                QVERIFY2(
                    !bareContainerRuleRe.match(chunk).hasMatch(),
                    qPrintable(fileName + QStringLiteral(": ") + chunk));
                // Check for selectorless rule starting with background:
                if (rawBgRe.match(chunk).hasMatch()) {
                    QVERIFY2(
                        chunk.contains(QLatin1Char('{')) && chunk.contains(QLatin1Char('#')),
                        qPrintable(fileName + QStringLiteral(": ") + chunk));
                }
                pos = end + 2;
            }
        }
    }

    void filePickerPreviewPaneIsScopedAndTooltipReadable() {
        const QPalette origPal = qApp->palette();
        qApp->setPalette(washi::theme::darkPalette());

        washi::file_picker::ImagePreviewFileDialog dlg;
        auto *pane = dlg.findChild<QFrame *>(QStringLiteral("imagePreviewPane"));
        QVERIFY(pane != nullptr);
        QVERIFY(pane->styleSheet().contains(QStringLiteral("QFrame#imagePreviewPane")));

        auto *tipHost = new QPushButton(QStringLiteral("Tip"), pane);
        tipHost->setToolTip(QStringLiteral("Preview tooltip"));
        dlg.show();
        QApplication::processEvents();

        QToolTip::showText(
            tipHost->mapToGlobal(tipHost->rect().center()),
            tipHost->toolTip(),
            tipHost);
        QApplication::processEvents();

        QLabel *tip = nullptr;
        for (QWidget *top : qApp->topLevelWidgets()) {
            if (auto *lbl = qobject_cast<QLabel *>(top);
                lbl && lbl->text() == tipHost->toolTip()) {
                tip = lbl;
                break;
            }
        }
        QVERIFY(tip != nullptr);
        QCOMPARE(
            tip->palette().color(QPalette::ToolTipBase).name(),
            qApp->palette().color(QPalette::ToolTipBase).name());

        QToolTip::hideText();
        QApplication::processEvents();
        qApp->setPalette(origPal);
    }

    void noteWidgetsAndStickyNoteAreScopedAndTooltipReadable() {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        washi::storage::setDb(std::make_shared<washi::storage::NoteDatabase>(
            tempDir.filePath(QStringLiteral("notes.db"))));

        const QPalette origPal = qApp->palette();
        qApp->setPalette(washi::theme::darkPalette());

        washi::StickyNoteInit init;
        init.content = QStringLiteral("Scoping body");
        init.autoCollapseOnBlur = false;
        washi::StickyNote note(init);
        note.show();
        note.openFindBar();
        QApplication::processEvents();

        QVERIFY(note.bgWidget()->styleSheet().contains(QStringLiteral("QWidget#noteBackground")));
        QVERIFY(note.textEdit()->styleSheet().contains(QStringLiteral("QTextEdit#noteBody")));
        QVERIFY(note.findBar()->styleSheet().contains(QStringLiteral("QWidget#findBar")));

        QLabel *titleLbl = note.titleBar()->dragHandle()->titleWidget()->labelWidget();
        titleLbl->setToolTip(QStringLiteral("Note Title Tooltip"));
        QToolTip::showText(
            titleLbl->mapToGlobal(titleLbl->rect().center()),
            titleLbl->toolTip(),
            titleLbl);
        QApplication::processEvents();

        QLabel *tip = nullptr;
        for (QWidget *top : qApp->topLevelWidgets()) {
            if (auto *lbl = qobject_cast<QLabel *>(top);
                lbl && lbl->text() == titleLbl->toolTip()) {
                tip = lbl;
                break;
            }
        }
        QVERIFY(tip != nullptr);
        QCOMPARE(
            tip->palette().color(QPalette::ToolTipBase).name(),
            qApp->palette().color(QPalette::ToolTipBase).name());

        QToolTip::hideText();
        note.close();
        QApplication::processEvents();
        qApp->setPalette(origPal);
        washi::storage::setDb(nullptr);
    }

    void secondaryWindowsAreScopedAndTooltipReadable() {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        qputenv("XDG_CONFIG_HOME", tempDir.filePath(QStringLiteral("cfg")).toUtf8());
        qputenv("XDG_DATA_HOME", tempDir.filePath(QStringLiteral("data")).toUtf8());
        washi::initializeApplication(
            *qApp,
            QStringLiteral("washi"),
            QStringLiteral("washi-test-scoping"),
            QStringLiteral("Washi Test"),
            QStringLiteral("washi-test-scoping"));
        washi::storage::setDb(std::make_shared<washi::storage::NoteDatabase>(
            tempDir.filePath(QStringLiteral("notes.db"))));

        const QPalette origPal = qApp->palette();
        qApp->setPalette(washi::theme::darkPalette());

        auto verifyTooltipReadable = [&](QWidget *tipHost) {
            QToolTip::showText(
                tipHost->mapToGlobal(tipHost->rect().center()),
                tipHost->toolTip(),
                tipHost);
            QApplication::processEvents();
            QLabel *tip = nullptr;
            for (QWidget *top : qApp->topLevelWidgets()) {
                if (auto *lbl = qobject_cast<QLabel *>(top);
                    lbl && lbl->text() == tipHost->toolTip()) {
                    tip = lbl;
                    break;
                }
            }
            QVERIFY(tip != nullptr);
            QCOMPARE(
                tip->palette().color(QPalette::ToolTipBase).name(),
                qApp->palette().color(QPalette::ToolTipBase).name());
            QToolTip::hideText();
            QApplication::processEvents();
        };

        washi::DecoratorPickerDialog picker;
        picker.show();
        QApplication::processEvents();
        verifyTooltipReadable(picker.closeButton());
        if (!picker.thumbnailCards().isEmpty()) {
            washi::DecoratorThumbnailCard *card = picker.thumbnailCards().first();
            card->setToolTip(QStringLiteral("Decorator Card Tooltip"));
            verifyTooltipReadable(card);
        }
        picker.close();

        washi::NotesListWindow notesList;
        notesList.show();
        QApplication::processEvents();
        verifyTooltipReadable(notesList.addButton());
        notesList.close();

        washi::PreferencesWindow prefs(true, true);
        prefs.show();
        QApplication::processEvents();
        verifyTooltipReadable(prefs.chromeHeader()->closeButton());
        prefs.close();

        qApp->setPalette(origPal);
        washi::storage::setDb(nullptr);
    }
};

QTEST_MAIN(StylesheetScopingTest)
#include "test_stylesheet_scoping.moc"
