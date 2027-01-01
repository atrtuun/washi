#include <QApplication>
#include <QEnterEvent>
#include <QFileInfo>
#include <QFrame>
#include <QImage>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPointer>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QTemporaryDir>
#include <QtTest>

#include <algorithm>
#include <cmath>
#include <memory>

#include "app_identity.h"
#include "config.h"
#include "decorator_manager.h"
#include "decorator_picker.h"
#include "focus_ring.h"
#include "note_decorator.h"
#include "note_widgets.h"
#include "note_window.h"
#include "storage.h"
#include "text_edit.h"
#include "theme.h"
#include "utils.h"

class DecoratorPickerTest : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(m_tempDir.isValid());
        qputenv("XDG_CONFIG_HOME", m_tempDir.filePath(QStringLiteral("cfg")).toUtf8());
        qputenv("XDG_DATA_HOME", m_tempDir.filePath(QStringLiteral("data")).toUtf8());
        qputenv("XDG_CACHE_HOME", m_tempDir.filePath(QStringLiteral("cache")).toUtf8());
        washi::initializeApplication(
            *qApp,
            QStringLiteral("washi"),
            QStringLiteral("washi-test-decorator-picker"),
            QStringLiteral("Washi Test"),
            QStringLiteral("washi-test-decorator-picker"));
        washi::focus_ring::install(*qApp);
        washi::storage::setDb(std::make_shared<washi::storage::NoteDatabase>(
            m_tempDir.filePath(QStringLiteral("notes.db"))));
    }

    void cleanupTestCase() {
        washi::StickyNote::setDecoratorPickerFactory(nullptr);
        washi::storage::setDb(nullptr);
    }

    void populatesThumbnailsAndChangesConfig() {
        washi::DecoratorPickerDialog picker(
            QStringLiteral("checklist"), 0.40, 0.75, QStringLiteral("top_left"), true, false);
        QCOMPARE(picker.currentDecorator(), QStringLiteral("checklist"));
        QCOMPARE(picker.currentAnchor(), QStringLiteral("top_left"));
        QVERIFY(qFuzzyCompare(picker.currentSize(), 0.40));
        QVERIFY(qFuzzyCompare(picker.currentOpacity(), 0.75));
        QVERIFY(picker.currentFlipH());
        QVERIFY(!picker.currentFlipV());

        const auto cards = picker.thumbnailCards();
        QVERIFY(cards.size() >= 5);
        bool foundChecklistSelected = false;
        for (const auto *card : cards) {
            if (card->decoratorId() == QStringLiteral("checklist")) {
                foundChecklistSelected = card->isSelected();
            }
        }
        QVERIFY(foundChecklistSelected);

        QSignalSpy selectedSpy(&picker, &washi::DecoratorPickerDialog::decoratorSelected);
        QSignalSpy configSpy(&picker, &washi::DecoratorPickerDialog::configChanged);

        picker.selectDecorator(QStringLiteral("folder"));
        QCOMPARE(picker.currentDecorator(), QStringLiteral("folder"));
        QVERIFY(!picker.currentFlipH());
        QVERIFY(!picker.currentFlipV());
        QCOMPARE(selectedSpy.count(), 1);
        QCOMPARE(selectedSpy.takeFirst().at(0).toString(), QStringLiteral("folder"));
        QCOMPARE(configSpy.count(), 1);
        configSpy.clear();

        auto it = picker.anchorButtons().find(QStringLiteral("center"));
        QVERIFY(it != picker.anchorButtons().end());
        it->second->click();
        QCOMPARE(picker.currentAnchor(), QStringLiteral("center"));
        QCOMPARE(configSpy.count(), 1);
        QCOMPARE(configSpy.takeFirst().at(3).toString(), QStringLiteral("center"));

        picker.sizeSlider()->setValue(55);
        QVERIFY(qFuzzyCompare(picker.currentSize(), 0.55));
        QCOMPARE(configSpy.count(), 1);
        QVERIFY(qFuzzyCompare(configSpy.takeFirst().at(1).toDouble(), 0.55));

        picker.opacitySlider()->setValue(60);
        QVERIFY(qFuzzyCompare(picker.currentOpacity(), 0.60));
        QCOMPARE(configSpy.count(), 1);
        QVERIFY(qFuzzyCompare(configSpy.takeFirst().at(2).toDouble(), 0.60));

        picker.flipHButton()->click();
        QVERIFY(picker.currentFlipH());
        picker.flipVButton()->click();
        QVERIFY(picker.currentFlipV());
        QCOMPARE(configSpy.count(), 2);
        const QList<QVariant> lastCfg = configSpy.last();
        QVERIFY(lastCfg.at(4).toBool());
        QVERIFY(lastCfg.at(5).toBool());
    }

    void turnOffDisablesControlsAndCustomImportDeleteWork() {
        QImage img(64, 64, QImage::Format_ARGB32);
        img.fill(Qt::red);
        const QString srcPath = m_tempDir.filePath(QStringLiteral("custom_art.png"));
        QVERIFY(img.save(srcPath));

        const std::optional<QString> customId =
            washi::decorators::importCustomDecorator(srcPath);
        QVERIFY(customId.has_value());

        washi::DecoratorPickerDialog picker(*customId);
        QVERIFY(picker.sizeSlider()->isEnabled());
        QVERIFY(picker.opacitySlider()->isEnabled());
        QVERIFY(picker.flipHButton()->isEnabled());

        washi::DecoratorThumbnailCard *customCard = nullptr;
        for (auto *card : picker.thumbnailCards()) {
            if (card->decoratorId() == *customId) {
                customCard = card;
                break;
            }
        }
        QVERIFY(customCard != nullptr);
        QVERIFY(customCard->isCustom());
        QVERIFY(customCard->deleteButton() != nullptr);

        picker.deleteCustomById(*customId);
        QCOMPARE(picker.currentDecorator(), QStringLiteral("none"));
        QVERIFY(!picker.sizeSlider()->isEnabled());
        QVERIFY(!picker.opacitySlider()->isEnabled());
        QVERIFY(!picker.flipHButton()->isEnabled());

        picker.selectDecorator(QStringLiteral("bonsai"));
        QVERIFY(picker.sizeSlider()->isEnabled());
        picker.offButton()->click();
        QCOMPARE(picker.currentDecorator(), QStringLiteral("none"));
        QVERIFY(!picker.sizeSlider()->isEnabled());

        washi::DecoratorPickerDialog removedPicker(QStringLiteral("vases"));
        QCOMPARE(removedPicker.currentDecorator(), QStringLiteral("none"));
        QVERIFY(!removedPicker.offButton()->isEnabled());
        QVERIFY(!removedPicker.sizeSlider()->isEnabled());
        QVERIFY(!removedPicker.opacitySlider()->isEnabled());
        QVERIFY(!removedPicker.flipHButton()->isEnabled());
    }

    void integratesWithStickyNoteFactory() {
        washi::StickyNote::setDecoratorPickerFactory([](washi::StickyNote *note) -> QWidget * {
            auto *picker = new washi::DecoratorPickerDialog(
                note->decoratorType(),
                note->decoratorSize(),
                note->decoratorOpacity(),
                note->decoratorAnchor(),
                note->decoratorFlipH(),
                note->decoratorFlipV());
            picker->setAttribute(Qt::WA_DeleteOnClose, true);
            QObject::connect(
                picker,
                &washi::DecoratorPickerDialog::configChanged,
                note,
                &washi::StickyNote::onDecoratorConfigChanged);
            return picker;
        });

        washi::StickyNoteInit init;
        init.content = QStringLiteral("Decorated note");
        init.autoCollapseOnBlur = false;
        washi::StickyNote note(init);
        note.show();
        QApplication::processEvents();

        QCOMPARE(note.decoratorType(), QStringLiteral("none"));
        QVERIFY(!note.isDecorated());

        auto *picker = new washi::DecoratorPickerDialog(
            note.decoratorType(),
            note.decoratorSize(),
            note.decoratorOpacity(),
            note.decoratorAnchor(),
            note.decoratorFlipH(),
            note.decoratorFlipV());
        picker->setAttribute(Qt::WA_DeleteOnClose, true);
        connect(
            picker,
            &washi::DecoratorPickerDialog::configChanged,
            &note,
            &washi::StickyNote::onDecoratorConfigChanged);
        note.attachDecoratorPicker(picker);
        QApplication::processEvents();

        QCOMPARE(picker->ownerNote(), &note);
        QCOMPARE(picker->currentDecorator(), QStringLiteral("none"));
        QVERIFY(!picker->offButton()->isEnabled());
        QVERIFY(!picker->sizeSlider()->isEnabled());

        picker->selectDecorator(QStringLiteral("folder"));
        QCOMPARE(note.decoratorType(), QStringLiteral("folder"));
        QVERIFY(note.isDecorated());
        QVERIFY(picker->offButton()->isEnabled());

        picker->close();
        QApplication::processEvents();
        note.close();
        QApplication::processEvents();
        washi::StickyNote::setDecoratorPickerFactory(nullptr);
    }

    void loadsLargeCustomDecoratorThumbnailsWithoutFullResCacheMiss() {
        QImage largeImg(1200, 900, QImage::Format_ARGB32);
        largeImg.fill(Qt::darkCyan);
        const QString srcPath = m_tempDir.filePath(QStringLiteral("large_thumb_art.png"));
        QVERIFY(largeImg.save(srcPath));

        const std::optional<QString> customId =
            washi::decorators::importCustomDecorator(srcPath);
        QVERIFY(customId.has_value());
        const QString storedPath = washi::decorators::getDecoratorImagePath(*customId);
        QVERIFY(!storedPath.isEmpty());

        washi::NoteDecorator::clearCachesForTest();
        washi::NoteDecorator dec(nullptr, *customId);
        QVERIFY(!washi::NoteDecorator::cachedSourceImage(storedPath).isNull());

        washi::DecoratorPickerDialog picker(*customId);
        washi::DecoratorThumbnailCard *customCard = nullptr;
        for (auto *card : picker.thumbnailCards()) {
            if (card->decoratorId() == *customId) {
                customCard = card;
                break;
            }
        }
        QVERIFY(customCard != nullptr);
        auto *thumbLabel = customCard->findChild<QLabel *>(QStringLiteral("decoratorThumbImage"));
        QVERIFY(thumbLabel != nullptr);
        QVERIFY(!thumbLabel->pixmap().isNull());

        picker.deleteCustomById(*customId);
        QVERIFY(washi::decorators::getDecoratorImagePath(*customId).isEmpty());
        QVERIFY(washi::NoteDecorator::cachedSourceImage(storedPath).isNull());
    }

    void missingCustomDecoratorSelfHealsToNone() {
        washi::DecoratorPickerDialog picker(
            QStringLiteral("custom:does_not_exist_999.png"),
            0.40,
            0.75,
            QStringLiteral("top_left"),
            true,
            true);
        QCOMPARE(picker.currentDecorator(), QStringLiteral("none"));
        QVERIFY(!picker.currentFlipH());
        QVERIFY(!picker.currentFlipV());
        QVERIFY(!picker.sizeSlider()->isEnabled());
        QVERIFY(!picker.offButton()->isEnabled());
    }

    void contextualDeleteConfirmationRespectsCancelAndConfirm() {
        QImage img(64, 64, QImage::Format_ARGB32);
        img.fill(Qt::magenta);
        const QString srcPath = m_tempDir.filePath(QStringLiteral("used_sticker.png"));
        QVERIFY(img.save(srcPath));

        const std::optional<QString> customId =
            washi::decorators::importCustomDecorator(srcPath);
        QVERIFY(customId.has_value());
        const QString storedPath = washi::decorators::getDecoratorImagePath(*customId);
        QVERIFY(!storedPath.isEmpty());

        const auto db = washi::storage::getDb();
        QVERIFY(db != nullptr);

        // Unused sticker (0 notes): deletes immediately without asking confirmation.
        {
            washi::DecoratorPickerDialog picker(*customId);
            bool confirmCalled = false;
            picker.setDeleteConfirmCallback([&](const QString &, int) {
                confirmCalled = true;
                return true;
            });
            QSignalSpy deletedSpy(&picker, &washi::DecoratorPickerDialog::customDecoratorDeleted);
            picker.deleteCustomById(*customId);
            QVERIFY(!confirmCalled);
            QCOMPARE(deletedSpy.count(), 1);
            QVERIFY(washi::decorators::getDecoratorImagePath(*customId).isEmpty());
        }

        // Re-import and assign to 2 notes in DB.
        const std::optional<QString> usedId =
            washi::decorators::importCustomDecorator(srcPath);
        QVERIFY(usedId.has_value());
        const QString usedPath = washi::decorators::getDecoratorImagePath(*usedId);
        QVERIFY(!usedPath.isEmpty());

        washi::storage::NoteRecord r1;
        r1.id = QStringLiteral("picker-note-1");
        r1.content = QStringLiteral("<p>One</p>");
        r1.decorated = *usedId;
        db->saveNote(r1, true);

        washi::storage::NoteRecord r2;
        r2.id = QStringLiteral("picker-note-2");
        r2.content = QStringLiteral("<p>Two</p>");
        r2.decorated = *usedId;
        db->saveNote(r2, false);

        washi::DecoratorPickerDialog picker(*usedId);
        QSignalSpy deletedSpy(&picker, &washi::DecoratorPickerDialog::customDecoratorDeleted);

        QString seenId;
        int seenCount = -1;
        bool shouldConfirm = false;
        picker.setDeleteConfirmCallback([&](const QString &id, int noteCount) {
            seenId = id;
            seenCount = noteCount;
            return shouldConfirm;
        });

        // Cancelling leaves file, DB references, and current decorator intact.
        picker.deleteCustomById(*usedId);
        QCOMPARE(seenId, *usedId);
        QCOMPARE(seenCount, 2);
        QCOMPARE(deletedSpy.count(), 0);
        QVERIFY(!washi::decorators::getDecoratorImagePath(*usedId).isEmpty());
        QCOMPARE(db->countNotesUsingDecorator(*usedId), 2);
        QCOMPARE(picker.currentDecorator(), *usedId);

        // Confirming deletes file, clears DB rows, evicts RAM cache, and emits signal.
        washi::NoteDecorator dec(nullptr, *usedId);
        QVERIFY(!washi::NoteDecorator::cachedSourceImage(usedPath).isNull());
        shouldConfirm = true;
        seenId.clear();
        seenCount = -1;
        picker.deleteCustomById(*usedId);
        QCOMPARE(seenId, *usedId);
        QCOMPARE(seenCount, 2);
        QCOMPARE(deletedSpy.count(), 1);
        QCOMPARE(deletedSpy.takeFirst().at(0).toString(), *usedId);
        QVERIFY(washi::decorators::getDecoratorImagePath(*usedId).isEmpty());
        QCOMPARE(db->countNotesUsingDecorator(*usedId), 0);
        QCOMPARE(db->getNote(QStringLiteral("picker-note-1"))->decorated, QStringLiteral("none"));
        QCOMPARE(db->getNote(QStringLiteral("picker-note-2"))->decorated, QStringLiteral("none"));
        QCOMPARE(picker.currentDecorator(), QStringLiteral("none"));
        QVERIFY(washi::NoteDecorator::cachedSourceImage(usedPath).isNull());
    }

    void carouselPreservesScrollOnClickAndDeleteAndRevealsActiveOnOpen() {
        QStringList customIds;
        for (int i = 1; i <= 6; ++i) {
            QImage img(64, 64, QImage::Format_ARGB32);
            img.fill(QColor::fromHsv((i * 50) % 360, 200, 220));
            const QString srcPath =
                m_tempDir.filePath(QStringLiteral("scroll_art_%1.png").arg(i));
            QVERIFY(img.save(srcPath));
            const std::optional<QString> id =
                washi::decorators::importCustomDecorator(srcPath);
            QVERIFY(id.has_value());
            customIds.append(*id);
        }

        washi::DecoratorPickerDialog picker(QStringLiteral("bonsai"));
        picker.show();
        QApplication::processEvents();
        QTest::qWait(20);

        QScrollArea *scrollArea = picker.previewScrollArea();
        QVERIFY(scrollArea != nullptr);
        QScrollBar *hBar = scrollArea->horizontalScrollBar();
        QVERIFY(hBar != nullptr);
        QVERIFY(hBar->maximum() > 0);

        hBar->setValue(hBar->maximum());
        QApplication::processEvents();
        const int beforeScroll = hBar->value();
        QVERIFY(beforeScroll > 0);

        const auto cards = picker.thumbnailCards();
        QVERIFY(cards.size() >= 9);
        const QRect viewportRect = scrollArea->viewport()->rect();
        washi::DecoratorThumbnailCard *targetCard = nullptr;
        for (int i = cards.size() - 1; i >= 0; --i) {
            auto *card = cards.at(i);
            if (!card || card->decoratorId() == QStringLiteral("bonsai")) {
                continue;
            }
            const QPoint topLeft = card->mapTo(scrollArea->viewport(), QPoint(0, 0));
            const QRect cardRect(topLeft, card->size());
            if (viewportRect.contains(cardRect)) {
                targetCard = card;
                break;
            }
        }
        QVERIFY(targetCard != nullptr);
        const QString targetId = targetCard->decoratorId();
        QPointer<washi::DecoratorThumbnailCard> clickedCard(targetCard);

        QTest::mouseClick(targetCard, Qt::LeftButton);
        QApplication::processEvents();
        QTest::qWait(20);

        QCOMPARE(picker.currentDecorator(), targetId);
        QVERIFY(!clickedCard.isNull());
        QVERIFY(clickedCard->isSelected());
        QCOMPARE(hBar->value(), beforeScroll);

        QString unusedCustomId;
        for (const QString &cid : customIds) {
            if (cid != targetId) {
                unusedCustomId = cid;
                break;
            }
        }
        QVERIFY(!unusedCustomId.isEmpty());
        picker.deleteCustomById(unusedCustomId);
        QApplication::processEvents();
        QTest::qWait(20);
        QVERIFY(hBar->value() > 0);

        QImage addedImg(64, 64, QImage::Format_ARGB32);
        addedImg.fill(Qt::yellow);
        const QString addedSrcPath = m_tempDir.filePath(QStringLiteral("scroll_art_7.png"));
        QVERIFY(addedImg.save(addedSrcPath));
        const std::optional<QString> addedId =
            washi::decorators::importCustomDecorator(addedSrcPath);
        QVERIFY(addedId.has_value());
        customIds.append(*addedId);

        picker.selectDecorator(*addedId);
        QApplication::processEvents();
        QTest::qWait(20);

        washi::DecoratorThumbnailCard *addedCard = nullptr;
        for (auto *card : picker.thumbnailCards()) {
            if (card && card->decoratorId() == *addedId) {
                addedCard = card;
                break;
            }
        }
        QVERIFY(addedCard != nullptr);
        QVERIFY(addedCard->isSelected());
        const QRect addedRect(
            addedCard->mapTo(scrollArea->viewport(), QPoint(0, 0)),
            addedCard->size());
        QVERIFY(scrollArea->viewport()->rect().contains(addedRect));

        QVERIFY(!picker.thumbnailCards().isEmpty());
        const QString rightmostId = picker.thumbnailCards().last()->decoratorId();
        picker.close();
        QApplication::processEvents();

        washi::DecoratorPickerDialog reopened(rightmostId);
        reopened.show();
        QTRY_VERIFY(reopened.previewScrollArea()->horizontalScrollBar()->value() > 0);

        washi::DecoratorThumbnailCard *activeCard = nullptr;
        for (auto *card : reopened.thumbnailCards()) {
            if (card && card->decoratorId() == rightmostId) {
                activeCard = card;
                break;
            }
        }
        QVERIFY(activeCard != nullptr);
        QVERIFY(activeCard->isSelected());
        QScrollArea *reopenedScroll = reopened.previewScrollArea();
        const QRect activeRect(
            activeCard->mapTo(reopenedScroll->viewport(), QPoint(0, 0)),
            activeCard->size());
        QVERIFY(reopenedScroll->viewport()->rect().contains(activeRect));

        reopened.close();
        QApplication::processEvents();

        for (const QString &cid : customIds) {
            if (!washi::decorators::getDecoratorImagePath(cid).isEmpty()) {
                washi::decorators::deleteCustomDecorator(cid);
            }
        }
    }

    void thumbnailCardsMatchNoteBodyColorIncludingCharcoal() {
        QImage img(64, 64, QImage::Format_ARGB32);
        img.fill(Qt::transparent);
        for (int y = 28; y < 36; ++y) {
            for (int x = 28; x < 36; ++x) {
                img.setPixelColor(x, y, Qt::black);
            }
        }
        const QString srcPath = m_tempDir.filePath(QStringLiteral("transparent_mark_art.png"));
        QVERIFY(img.save(srcPath));

        const std::optional<QString> customId =
            washi::decorators::importCustomDecorator(srcPath);
        QVERIFY(customId.has_value());

        auto sampleCardCorner = [](washi::DecoratorThumbnailCard *card) -> QColor {
            const QImage grabbed = card->grab().toImage();
            const double dpr = grabbed.devicePixelRatio();
            const int px = static_cast<int>(std::lround(8.0 * dpr));
            return grabbed.pixelColor(px, px);
        };

        auto verifyPickerColors = [&](const QString &themeBgSpec,
                                      const QColor &expectedColor,
                                      bool checkHighLuminance) {
            washi::DecoratorPickerDialog picker(
                QStringLiteral("bonsai"),
                washi::config::kDefaultDecoratorSize,
                washi::config::kDefaultDecoratorOpacity,
                QString::fromLatin1(washi::config::kDefaultDecoratorAnchor),
                false,
                false,
                themeBgSpec);
            QCOMPARE(picker.previewBgColor(), expectedColor);
            picker.show();
            QApplication::processEvents();

            washi::DecoratorThumbnailCard *customCard = nullptr;
            for (auto *card : picker.thumbnailCards()) {
                if (card && card->decoratorId() == *customId) {
                    customCard = card;
                    break;
                }
            }
            QVERIFY(customCard != nullptr);
            QCOMPARE(customCard->previewBgColor(), expectedColor);
            QVERIFY(!customCard->isSelected());
            QVERIFY(customCard->styleSheet().contains(
                QStringLiteral("QFrame#decoratorThumbnailCard")));
            QVERIFY(customCard->styleSheet().contains(
                expectedColor.name(), Qt::CaseInsensitive));

            if (auto *scroll = picker.previewScrollArea()) {
                scroll->ensureWidgetVisible(customCard, 4, 0);
                QApplication::processEvents();
            }

            const QColor unselectedColor = sampleCardCorner(customCard);
            QCOMPARE(unselectedColor, expectedColor);
            if (checkHighLuminance) {
                QVERIFY(washi::theme::relativeLuminance(unselectedColor) > 0.70);
            }

            picker.selectDecorator(*customId);
            QApplication::processEvents();

            QVERIFY(customCard->isSelected());
            QVERIFY(customCard->styleSheet().contains(
                QStringLiteral("QFrame#decoratorThumbnailCard")));
            QVERIFY(customCard->styleSheet().contains(
                expectedColor.name(), Qt::CaseInsensitive));
            QVERIFY(customCard->styleSheet().contains(
                QLatin1String(washi::theme::kFocusRingColor), Qt::CaseInsensitive));

            const QColor selectedColor = sampleCardCorner(customCard);
            QCOMPARE(selectedColor, expectedColor);
            if (checkHighLuminance) {
                QVERIFY(washi::theme::relativeLuminance(selectedColor) > 0.70);
            }

            picker.close();
            QApplication::processEvents();
        };

        // 1. Default fallback (#f0f0f0) when no note color is passed
        verifyPickerColors(QString(), QColor(QStringLiteral("#f0f0f0")), true);

        // 2. Light note theme (pink)
        const QString pinkBg = washi::utils::getTheme(QStringLiteral("pink")).bg;
        QVERIFY(!washi::utils::isDarkColor(pinkBg));
        verifyPickerColors(pinkBg, QColor(pinkBg), false);

        // 3. Dark note theme (charcoal, true WYSIWYG)
        const QString charcoalBg = washi::utils::getTheme(QStringLiteral("charcoal")).bg;
        verifyPickerColors(charcoalBg, QColor(charcoalBg), false);

        washi::DecoratorThumbnailCard missingCard(
            QStringLiteral("custom:missing.png"),
            m_tempDir.filePath(QStringLiteral("does_not_exist.png")),
            false,
            true,
            charcoalBg);
        auto *missingLabel =
            missingCard.findChild<QLabel *>(QStringLiteral("decoratorThumbImage"));
        QVERIFY(missingLabel != nullptr);
        QCOMPARE(missingLabel->text(), QStringLiteral("?"));
        QVERIFY(missingLabel->styleSheet().contains(QStringLiteral("#a8a8a8")));

        QVERIFY(washi::decorators::deleteCustomDecorator(*customId));
    }

    void svgThumbnailCardRendersCrisplyWithoutFallback() {
        const QString svgPath = m_tempDir.filePath(QStringLiteral("thumb_vector.svg"));
        {
            QFile f(svgPath);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(
                "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 120 80\">"
                "<rect x=\"12\" y=\"12\" width=\"96\" height=\"56\" rx=\"8\" fill=\"#4caf50\"/>"
                "</svg>");
        }
        const std::optional<QString> customId =
            washi::decorators::importCustomDecorator(svgPath);
        QVERIFY(customId.has_value());
        const QString storedPath = washi::decorators::getDecoratorImagePath(*customId);
        QVERIFY(!storedPath.isEmpty());

        washi::DecoratorThumbnailCard card(*customId, storedPath, false, true);
        card.show();
        QApplication::processEvents();

        auto *thumbLabel = card.findChild<QLabel *>(QStringLiteral("decoratorThumbImage"));
        QVERIFY(thumbLabel != nullptr);
        QCOMPARE(thumbLabel->text(), QString());
        QVERIFY(!thumbLabel->pixmap().isNull());

        QVERIFY(washi::decorators::deleteCustomDecorator(*customId));
    }

    void lazyLoadsOffscreenThumbnailsAndUsesThumbnailDiskCache() {
        QStringList customIds;
        QStringList thumbPaths;
        for (int i = 0; i < 10; ++i) {
            QImage img(200, 150, QImage::Format_ARGB32);
            img.fill(QColor::fromHsv((i * 35) % 360, 190, 210));
            const QString srcPath =
                m_tempDir.filePath(QStringLiteral("lazy_art_%1.png").arg(i));
            QVERIFY(img.save(srcPath));
            const std::optional<QString> id =
                washi::decorators::importCustomDecorator(srcPath);
            QVERIFY(id.has_value());
            customIds.append(*id);
        }

        const QString bonsaiPath =
            washi::decorators::getDecoratorImagePath(QStringLiteral("bonsai"));
        const QString bonsaiThumbPath =
            washi::decorators::cachedDecoratorThumbnailPath(bonsaiPath, 56);
        QVERIFY(!bonsaiThumbPath.isEmpty());

        washi::DecoratorPickerDialog picker(QStringLiteral("bonsai"));
        const auto cards = picker.thumbnailCards();
        QVERIFY(cards.size() >= 15);

        washi::DecoratorThumbnailCard *firstCard = cards.first();
        washi::DecoratorThumbnailCard *lastCard = cards.last();
        QVERIFY(firstCard != nullptr);
        QVERIFY(lastCard != nullptr);
        QVERIFY(firstCard->hasThumbnail());
        QVERIFY(!lastCard->hasThumbnail());

        const double cardDpr = std::round(
            std::clamp(static_cast<double>(lastCard->devicePixelRatioF()), 1.0, 4.0) * 1000.0) /
            1000.0;
        const int physPx = std::max(1, static_cast<int>(std::lround(56.0 * cardDpr)));
        const QString firstThumbPath =
            washi::decorators::cachedDecoratorThumbnailPath(firstCard->imagePath(), physPx);
        const QString lastThumbPath =
            washi::decorators::cachedDecoratorThumbnailPath(lastCard->imagePath(), physPx);
        QVERIFY(!firstThumbPath.isEmpty());
        QVERIFY(!lastThumbPath.isEmpty());
        QVERIFY(QFileInfo::exists(firstThumbPath));
        QVERIFY(!QFileInfo::exists(lastThumbPath));

        for (const QString &cid : customIds) {
            const QString p = washi::decorators::getDecoratorImagePath(cid);
            thumbPaths.append(washi::decorators::cachedDecoratorThumbnailPath(p, physPx));
        }

        // Opening the dialog schedules background generation for all off-screen cards.
        picker.show();
        QTRY_VERIFY(lastCard->hasThumbnail());
        for (washi::DecoratorThumbnailCard *card : cards) {
            QTRY_VERIFY(card->hasThumbnail());
            auto *lbl = card->findChild<QLabel *>(QStringLiteral("decoratorThumbImage"));
            QVERIFY(lbl != nullptr);
            QVERIFY(!lbl->pixmap().isNull());
        }
        QVERIFY(QFileInfo::exists(lastThumbPath));

        const QString rightmostId = lastCard->decoratorId();
        picker.close();
        QApplication::processEvents();

        // Reopening on the rightmost card hits the warm disk cache eagerly in ctor.
        washi::DecoratorPickerDialog reopened(rightmostId);
        washi::DecoratorThumbnailCard *reopenedLast = nullptr;
        for (auto *card : reopened.thumbnailCards()) {
            if (card && card->decoratorId() == rightmostId) {
                reopenedLast = card;
                break;
            }
        }
        QVERIFY(reopenedLast != nullptr);
        QVERIFY(reopenedLast->hasThumbnail());
        auto *reopenedLbl =
            reopenedLast->findChild<QLabel *>(QStringLiteral("decoratorThumbImage"));
        QVERIFY(reopenedLbl != nullptr);
        QVERIFY(!reopenedLbl->pixmap().isNull());
        reopened.close();
        QApplication::processEvents();

        for (const QString &cid : customIds) {
            QVERIFY(washi::decorators::deleteCustomDecorator(cid));
        }
        for (const QString &tp : thumbPaths) {
            if (!tp.isEmpty()) {
                QVERIFY(!QFileInfo::exists(tp));
            }
        }
    }

    void libraryFooterPlacesAddAndTurnOffSideBySideWithDisabledStyle() {
        washi::DecoratorPickerDialog picker(QStringLiteral("bonsai"));
        QPushButton *addBtn = picker.addButton();
        QPushButton *offBtn = picker.offButton();
        QPushButton *flipHBtn = picker.flipHButton();
        QPushButton *flipVBtn = picker.flipVButton();
        QSlider *sizeSlider = picker.sizeSlider();
        QSlider *opacitySlider = picker.opacitySlider();
        QVERIFY(addBtn != nullptr);
        QVERIFY(offBtn != nullptr);
        QVERIFY(flipHBtn != nullptr);
        QVERIFY(flipVBtn != nullptr);
        QVERIFY(sizeSlider != nullptr);
        QVERIFY(opacitySlider != nullptr);

        QFrame *libraryFrame = picker.findChild<QFrame *>(QStringLiteral("libraryFrame"));
        QFrame *controlsFrame = picker.findChild<QFrame *>(QStringLiteral("controlsFrame"));
        QVERIFY(libraryFrame != nullptr);
        QVERIFY(controlsFrame != nullptr);
        QVERIFY(picker.findChild<QFrame *>(QStringLiteral("guidelinesCard")) == nullptr);
        QVERIFY(picker.findChild<QLabel *>(QStringLiteral("guidelinesTitle")) == nullptr);
        QVERIFY(picker.findChild<QLabel *>(QStringLiteral("guidelinesBody")) == nullptr);

        auto *hintLbl = picker.findChild<QLabel *>(QStringLiteral("libraryImportHint"));
        QVERIFY(hintLbl != nullptr);
        QCOMPARE(hintLbl->parentWidget(), libraryFrame);
        QCOMPARE(
            hintLbl->text(),
            QStringLiteral("PNG, WebP, SVG, JPG \u00B7 Transparent images blend best"));
        QVERIFY(hintLbl->styleSheet().isEmpty());

        auto *sizeTitleLbl = picker.findChild<QLabel *>(QStringLiteral("controlTitle_resize"));
        QVERIFY(sizeTitleLbl != nullptr);
        QCOMPARE(sizeTitleLbl->text(), QStringLiteral("Size:"));

        QCOMPARE(addBtn->parentWidget(), libraryFrame);
        QCOMPARE(offBtn->parentWidget(), libraryFrame);
        QCOMPARE(addBtn->text(), QStringLiteral("Add Custom..."));
        QCOMPARE(offBtn->text(), QStringLiteral("Turn Off"));
        QVERIFY(!addBtn->toolTip().isEmpty());
        QVERIFY(!offBtn->toolTip().isEmpty());
        QVERIFY(!addBtn->icon().isNull());
        QVERIFY(!offBtn->icon().isNull());

        picker.show();
        QApplication::processEvents();

        const QRect addGeo = addBtn->geometry();
        const QRect offGeo = offBtn->geometry();
        QCOMPARE(addGeo.y(), offGeo.y());
        QCOMPARE(addGeo.height(), offGeo.height());
        QVERIFY(offGeo.x() > addGeo.right());
        QVERIFY(addBtn->sizeHint().width() <= addBtn->width());
        QVERIFY(offBtn->sizeHint().width() <= offBtn->width());

        QVERIFY(hintLbl->y() >= addGeo.bottom());
        QVERIFY(hintLbl->y() >= offGeo.bottom());
        QVERIFY(hintLbl->geometry().right() <= libraryFrame->width());
        QVERIFY(hintLbl->geometry().bottom() <= libraryFrame->height());

        QVERIFY(libraryFrame->y() < controlsFrame->y());

        const QRect addInDialog(addBtn->mapTo(&picker, QPoint(0, 0)), addBtn->size());
        const QRect offInDialog(offBtn->mapTo(&picker, QPoint(0, 0)), offBtn->size());
        const QRect flipHInDialog(flipHBtn->mapTo(&picker, QPoint(0, 0)), flipHBtn->size());
        const QRect flipVInDialog(flipVBtn->mapTo(&picker, QPoint(0, 0)), flipVBtn->size());
        const QRect sizeSliderInDialog(
            sizeSlider->mapTo(&picker, QPoint(0, 0)), sizeSlider->size());
        const QRect opacitySliderInDialog(
            opacitySlider->mapTo(&picker, QPoint(0, 0)), opacitySlider->size());

        QCOMPARE(addInDialog.left(), flipHInDialog.left());
        QCOMPARE(offInDialog.right(), flipVInDialog.right());
        QCOMPARE(addInDialog.right(), flipHInDialog.right());
        QCOMPARE(offInDialog.left(), flipVInDialog.left());
        QCOMPARE(flipHBtn->width(), flipVBtn->width());
        QCOMPARE(sizeSliderInDialog.left(), addInDialog.left());
        QCOMPARE(sizeSliderInDialog.right(), offInDialog.right());
        QCOMPARE(opacitySliderInDialog.left(), addInDialog.left());
        QCOMPARE(opacitySliderInDialog.right(), offInDialog.right());

        const QString offQss = offBtn->styleSheet();
        QVERIFY(offQss.contains(QStringLiteral("QPushButton#turnOffDecoBtn:disabled")));
        QVERIFY(offQss.contains(QStringLiteral("#2f2f2f"), Qt::CaseInsensitive));
        QVERIFY(offQss.contains(QStringLiteral("#3c3c3c"), Qt::CaseInsensitive));
        QVERIFY(offQss.contains(QStringLiteral("#757575"), Qt::CaseInsensitive));
        QVERIFY(!offQss.contains(QStringLiteral("opacity:"), Qt::CaseInsensitive));
        QVERIFY(offQss.contains(QStringLiteral("#3a2424"), Qt::CaseInsensitive));
        QVERIFY(offQss.contains(QStringLiteral("#e57373"), Qt::CaseInsensitive));
        QVERIFY(offQss.contains(QStringLiteral("#5a3030"), Qt::CaseInsensitive));
        QVERIFY(!offQss.contains(QStringLiteral("rgba"), Qt::CaseInsensitive));
        QVERIFY(!offQss.contains(QStringLiteral("transparent"), Qt::CaseInsensitive));

        QCOMPARE(addBtn->nextInFocusChain(), offBtn);

        QVERIFY(offBtn->isEnabled());
        picker.selectDecorator(QStringLiteral("none"));
        QVERIFY(!offBtn->isEnabled());
        QVERIFY(!offBtn->icon().isNull());

        const QImage disabledImg =
            offBtn->icon().pixmap(offBtn->iconSize(), QIcon::Disabled).toImage();
        QVERIFY(!disabledImg.isNull());
        int opaquePixels = 0;
        for (int y = 0; y < disabledImg.height(); ++y) {
            for (int x = 0; x < disabledImg.width(); ++x) {
                const QColor c = disabledImg.pixelColor(x, y);
                if (c.alpha() == 0) {
                    continue;
                }
                ++opaquePixels;
                QVERIFY(std::abs(c.red() - c.green()) <= 2);
                QVERIFY(std::abs(c.green() - c.blue()) <= 2);
            }
        }
        QVERIFY(opaquePixels > 0);

        picker.selectDecorator(QStringLiteral("bonsai"));
        QVERIFY(offBtn->isEnabled());
        QVERIFY(!offBtn->icon().isNull());

        picker.close();
        QApplication::processEvents();
    }

    void customDeleteButtonHidesAfterPointerClickAndTracksKeyboardFocus() {
        QImage img1(64, 64, QImage::Format_ARGB32);
        img1.fill(Qt::red);
        const QString srcPath1 = m_tempDir.filePath(QStringLiteral("del_vis_1.png"));
        QVERIFY(img1.save(srcPath1));
        const std::optional<QString> customId1 =
            washi::decorators::importCustomDecorator(srcPath1);
        QVERIFY(customId1.has_value());

        QImage img2(64, 64, QImage::Format_ARGB32);
        img2.fill(Qt::blue);
        const QString srcPath2 = m_tempDir.filePath(QStringLiteral("del_vis_2.png"));
        QVERIFY(img2.save(srcPath2));
        const std::optional<QString> customId2 =
            washi::decorators::importCustomDecorator(srcPath2);
        QVERIFY(customId2.has_value());

        washi::DecoratorPickerDialog picker(QStringLiteral("bonsai"));
        picker.show();
        picker.activateWindow();
        QApplication::processEvents();
        washi::focus_ring::setKeyboardNavigation(false);

        auto findCard = [&](const QString &id) -> washi::DecoratorThumbnailCard * {
            for (auto *card : picker.thumbnailCards()) {
                if (card && card->decoratorId() == id) {
                    return card;
                }
            }
            return nullptr;
        };

        washi::DecoratorThumbnailCard *card1 = findCard(*customId1);
        washi::DecoratorThumbnailCard *card2 = findCard(*customId2);
        QVERIFY(card1 != nullptr);
        QVERIFY(card2 != nullptr);
        QVERIFY(card1->deleteButton() != nullptr);
        QVERIFY(card2->deleteButton() != nullptr);

        if (auto *scroll = picker.previewScrollArea()) {
            scroll->ensureWidgetVisible(card1, 4, 0);
            scroll->ensureWidgetVisible(card2, 4, 0);
            QApplication::processEvents();
        }

        QVERIFY(!card1->deleteButton()->isVisible());
        QVERIFY(!card2->deleteButton()->isVisible());

        // Hovering card1 reveals its delete button.
        card1->setAttribute(Qt::WA_UnderMouse, true);
        QEnterEvent enter1(QPointF(8.0, 8.0), QPointF(8.0, 8.0), QPointF(8.0, 8.0));
        QCoreApplication::sendEvent(card1, &enter1);
        QVERIFY(card1->deleteButton()->isVisible());

        // Pointer click selects card1 and gives it pointer focus (not keyboard focus).
        QTest::mouseClick(card1, Qt::LeftButton);
        QApplication::processEvents();
        QVERIFY(card1->isSelected());
        QVERIFY(card1->hasFocus());
        QVERIFY(!washi::focus_ring::isFocusVisible(card1));

        // Pointer leaving card1 must hide its delete button even while selected & mouse-focused.
        card1->setAttribute(Qt::WA_UnderMouse, false);
        QEvent leave1(QEvent::Leave);
        QCoreApplication::sendEvent(card1, &leave1);
        QVERIFY(card1->isSelected());
        QVERIFY(card1->hasFocus());
        QVERIFY(!card1->deleteButton()->isVisible());

        // Hovering card2 reveals only card2's delete button, then hides on leave.
        card2->setAttribute(Qt::WA_UnderMouse, true);
        QEnterEvent enter2(QPointF(8.0, 8.0), QPointF(8.0, 8.0), QPointF(8.0, 8.0));
        QCoreApplication::sendEvent(card2, &enter2);
        QVERIFY(card2->deleteButton()->isVisible());
        QVERIFY(!card1->deleteButton()->isVisible());

        card2->setAttribute(Qt::WA_UnderMouse, false);
        QEvent leave2(QEvent::Leave);
        QCoreApplication::sendEvent(card2, &leave2);
        QVERIFY(!card2->deleteButton()->isVisible());

        // Keyboard focus transitions across card1 -> card1->deleteButton() -> card2.
        picker.closeButton()->setFocus(Qt::OtherFocusReason);
        QApplication::processEvents();

        card1->setFocus(Qt::TabFocusReason);
        QApplication::processEvents();
        QVERIFY(washi::focus_ring::isFocusVisible(card1));
        QVERIFY(card1->deleteButton()->isVisible());

        card1->deleteButton()->setFocus(Qt::TabFocusReason);
        QApplication::processEvents();
        QVERIFY(washi::focus_ring::isFocusVisible(card1->deleteButton()));
        QVERIFY(card1->deleteButton()->isVisible());

        card2->setFocus(Qt::TabFocusReason);
        QApplication::processEvents();
        QVERIFY(!card1->deleteButton()->isVisible());
        QVERIFY(washi::focus_ring::isFocusVisible(card2));
        QVERIFY(card2->deleteButton()->isVisible());

        // Clicking non-focusable chrome clears keyboard navigation and hides card2's delete button.
        auto *styleLabel = picker.findChild<QLabel *>(QStringLiteral("libraryStyleLabel"));
        QVERIFY(styleLabel != nullptr);
        const QPointF labelPos(4.0, 4.0);
        const QPointF globalLabelPos = styleLabel->mapToGlobal(labelPos.toPoint());
        QMouseEvent chromePress(
            QEvent::MouseButtonPress,
            labelPos,
            globalLabelPos,
            Qt::LeftButton,
            Qt::LeftButton,
            Qt::NoModifier);
        QCoreApplication::sendEvent(styleLabel, &chromePress);
        QApplication::processEvents();
        QVERIFY(!washi::focus_ring::keyboardNavigationActive());
        QVERIFY(!card2->deleteButton()->isVisible());

        picker.close();
        QApplication::processEvents();
        QVERIFY(washi::decorators::deleteCustomDecorator(*customId1));
        QVERIFY(washi::decorators::deleteCustomDecorator(*customId2));
    }

    void dismissesOnOutsideClickAndFocusLossWhileStayingOpenForOwnerNote() {
        washi::StickyNoteInit initA;
        initA.noteId = QStringLiteral("picker-owner-a");
        initA.content = QStringLiteral("Owner note body");
        initA.theme = QStringLiteral("yellow");
        initA.decorated = QStringLiteral("bonsai");
        initA.autoCollapseOnBlur = false;
        washi::StickyNote noteA(initA);
        noteA.move(120, 120);
        noteA.show();
        noteA.activateWindow();

        washi::StickyNoteInit initB;
        initB.noteId = QStringLiteral("picker-other-b");
        initB.content = QStringLiteral("Other note body");
        initB.autoCollapseOnBlur = false;
        washi::StickyNote noteB(initB);
        noteB.move(580, 120);
        noteB.show();

        QWidget otherWin;
        otherWin.setWindowTitle(QStringLiteral("External Window"));
        otherWin.resize(220, 140);
        otherWin.move(620, 420);
        otherWin.show();

        noteA.activateWindow();
        QApplication::processEvents();

        washi::DecoratorPickerDialog picker(
            noteA.decoratorType(),
            noteA.decoratorSize(),
            noteA.decoratorOpacity(),
            noteA.decoratorAnchor(),
            noteA.decoratorFlipH(),
            noteA.decoratorFlipV(),
            washi::utils::getTheme(noteA.themeName()).bg);
        connect(
            &picker,
            &washi::DecoratorPickerDialog::configChanged,
            &noteA,
            &washi::StickyNote::onDecoratorConfigChanged);
        noteA.attachDecoratorPicker(&picker);
        QApplication::processEvents();

        QCOMPARE(picker.ownerNote(), &noteA);
        QVERIFY(picker.isVisible());
        QVERIFY(noteA.isFocused());

        // Clicking inside the picker itself keeps it open.
        QTest::mouseClick(picker.flipHButton(), Qt::LeftButton);
        QApplication::processEvents();
        QTest::qWait(60);
        QVERIFY(picker.isVisible());

        // Clicking/activating inside the corresponding owner note keeps the picker open.
        QVERIFY(noteA.textEdit() != nullptr);
        QTest::mouseClick(noteA.textEdit()->viewport(), Qt::LeftButton);
        noteA.activateWindow();
        QApplication::processEvents();
        QTest::qWait(60);
        QVERIFY(picker.isVisible());
        QVERIFY(noteA.isFocused());

        // Moving the owner note (including near the right screen edge) clamps & keeps picker open.
        noteA.move(noteA.pos() + QPoint(24, 18));
        QApplication::processEvents();
        QTest::qWait(60);
        QVERIFY(picker.isVisible());

        QScreen *scr = picker.screen() ? picker.screen() : QApplication::primaryScreen();
        if (scr) {
            const QRect avail = washi::utils::availableScreenGeometry(scr);
            noteA.move(avail.right() - 80, avail.top() + 80);
            QApplication::processEvents();
            QTest::qWait(60);
            QVERIFY(picker.isVisible());
            QVERIFY(avail.contains(picker.geometry()));
        }

        // Resizing the owner note keeps the picker open.
        noteA.setFixedSize(noteA.width() + 20, noteA.height() + 10);
        QApplication::processEvents();
        QTest::qWait(60);
        QVERIFY(picker.isVisible());

        // Changing the owner note's theme live-updates thumbnail preview background in-place.
        QVERIFY(!picker.thumbnailCards().isEmpty());
        QPointer<washi::DecoratorThumbnailCard> firstCardBefore = picker.thumbnailCards().first();
        const int scrollBefore = picker.previewScrollArea()->horizontalScrollBar()->value();
        QVERIFY(QMetaObject::invokeMethod(
            &noteA, "changeTheme", Q_ARG(QString, QStringLiteral("charcoal"))));
        QApplication::processEvents();
        QTest::qWait(60);
        QVERIFY(picker.isVisible());
        const QColor charcoalBg(washi::utils::getTheme(QStringLiteral("charcoal")).bg);
        QCOMPARE(picker.previewBgColor(), charcoalBg);
        QCOMPARE(picker.thumbnailCards().first(), firstCardBefore.data());
        QCOMPARE(firstCardBefore->previewBgColor(), charcoalBg);
        QCOMPARE(picker.previewScrollArea()->horizontalScrollBar()->value(), scrollBefore);

        // Even while noteA is active (picker itself inactive), activating an external window dismisses picker.
        noteA.activateWindow();
        QApplication::processEvents();
        QVERIFY(!picker.isActiveWindow());
        otherWin.activateWindow();
        QApplication::processEvents();
        QTRY_VERIFY_WITH_TIMEOUT(!picker.isVisible(), 500);
        QVERIFY(picker.wasDismissedExternally());

        // Re-open picker on noteA, then click on another Washi note (noteB) -> dismisses picker.
        washi::DecoratorPickerDialog picker2(
            noteA.decoratorType(),
            noteA.decoratorSize(),
            noteA.decoratorOpacity(),
            noteA.decoratorAnchor(),
            noteA.decoratorFlipH(),
            noteA.decoratorFlipV(),
            washi::utils::getTheme(noteA.themeName()).bg);
        noteA.attachDecoratorPicker(&picker2);
        QApplication::processEvents();
        QVERIFY(picker2.isVisible());

        QTest::mouseClick(&noteB, Qt::LeftButton);
        QApplication::processEvents();
        QTRY_VERIFY_WITH_TIMEOUT(!picker2.isVisible(), 500);
        QVERIFY(picker2.wasDismissedExternally());
        QVERIFY(!noteA.isFocused());

        otherWin.close();
        noteB.close();
        noteA.close();
        QApplication::processEvents();
    }

    void explicitCloseRestoresOwnerNoteFocusAndAutoCollapseRespectsOutsideDismiss() {
        washi::StickyNoteInit init;
        init.noteId = QStringLiteral("picker-autocollapse-a");
        init.content = QStringLiteral("Blur collapse note");
        init.decorated = QStringLiteral("bonsai");
        init.autoCollapseOnBlur = true;
        init.pinned = false;
        init.keepOnDesktop = false;
        washi::StickyNote noteA(init);
        noteA.show();
        noteA.activateWindow();
        QApplication::processEvents();

        washi::DecoratorPickerDialog picker(
            noteA.decoratorType(),
            noteA.decoratorSize(),
            noteA.decoratorOpacity(),
            noteA.decoratorAnchor(),
            noteA.decoratorFlipH(),
            noteA.decoratorFlipV(),
            washi::utils::getTheme(noteA.themeName()).bg);
        connect(
            &picker,
            &washi::DecoratorPickerDialog::configChanged,
            &noteA,
            &washi::StickyNote::onDecoratorConfigChanged);
        noteA.attachDecoratorPicker(&picker);
        QApplication::processEvents();
        QVERIFY(picker.isVisible());

        // Esc closes picker explicitly -> restores note focus and does NOT auto-collapse noteA.
        QTest::keyClick(&picker, Qt::Key_Escape);
        QApplication::processEvents();
        QVERIFY(!picker.isVisible());
        QVERIFY(!picker.wasDismissedExternally());
        QTest::qWait(washi::config::kAutoCollapseSettleMs + 60);
        QVERIFY(!noteA.isCollapsed());
        QVERIFY(noteA.isFocused());

        // Re-open and click Turn Off -> restores note focus and does NOT auto-collapse noteA.
        noteA.attachDecoratorPicker(&picker);
        QApplication::processEvents();
        QVERIFY(picker.isVisible());
        picker.offButton()->click();
        QApplication::processEvents();
        QVERIFY(!picker.isVisible());
        QVERIFY(!picker.wasDismissedExternally());
        QTest::qWait(washi::config::kAutoCollapseSettleMs + 60);
        QVERIFY(!noteA.isCollapsed());

        // Re-open and lose focus to an external window -> picker closes externally & noteA auto-collapses.
        washi::DecoratorPickerDialog picker2(
            QStringLiteral("bonsai"),
            noteA.decoratorSize(),
            noteA.decoratorOpacity(),
            noteA.decoratorAnchor(),
            false,
            false,
            washi::utils::getTheme(noteA.themeName()).bg);
        noteA.attachDecoratorPicker(&picker2);
        QApplication::processEvents();
        QVERIFY(picker2.isVisible());

        QWidget otherWin;
        otherWin.setWindowTitle(QStringLiteral("Other App"));
        otherWin.resize(180, 120);
        otherWin.show();
        otherWin.activateWindow();
        QApplication::processEvents();

        QTRY_VERIFY_WITH_TIMEOUT(!picker2.isVisible(), 500);
        QVERIFY(picker2.wasDismissedExternally());
        QTRY_VERIFY_WITH_TIMEOUT(noteA.isCollapsed(), 500);

        otherWin.close();
        noteA.close();
        QApplication::processEvents();
    }

    void modalChildDialogAndNoteHideAndOptionsToggleAndArrowNav() {
        QImage img(64, 64, QImage::Format_ARGB32);
        img.fill(Qt::cyan);
        const QString srcPath = m_tempDir.filePath(QStringLiteral("modal_guard_art.png"));
        QVERIFY(img.save(srcPath));
        const std::optional<QString> customId =
            washi::decorators::importCustomDecorator(srcPath);
        QVERIFY(customId.has_value());

        const auto db = washi::storage::getDb();
        QVERIFY(db != nullptr);
        washi::storage::NoteRecord rec;
        rec.id = QStringLiteral("modal-guard-db-note");
        rec.content = QStringLiteral("<p>Uses custom</p>");
        rec.decorated = *customId;
        db->saveNote(rec, false);

        washi::StickyNote::setDecoratorPickerFactory([](washi::StickyNote *note) -> QWidget * {
            auto *picker = new washi::DecoratorPickerDialog(
                note->decoratorType(),
                note->decoratorSize(),
                note->decoratorOpacity(),
                note->decoratorAnchor(),
                note->decoratorFlipH(),
                note->decoratorFlipV(),
                washi::utils::getTheme(note->themeName()).bg);
            picker->setAttribute(Qt::WA_DeleteOnClose, true);
            picker->setOwnerNote(note);
            QObject::connect(
                picker,
                &washi::DecoratorPickerDialog::configChanged,
                note,
                &washi::StickyNote::onDecoratorConfigChanged);
            return picker;
        });

        washi::StickyNoteInit init;
        init.noteId = QStringLiteral("modal-guard-note-a");
        init.content = QStringLiteral("Note body");
        init.autoCollapseOnBlur = false;
        washi::StickyNote noteA(init);
        noteA.show();
        noteA.activateWindow();
        QApplication::processEvents();

        QVERIFY(QMetaObject::invokeMethod(&noteA, "showDecoratorPicker"));
        QApplication::processEvents();

        QPointer<washi::DecoratorPickerDialog> picker =
            qobject_cast<washi::DecoratorPickerDialog *>(noteA.decoratorPicker());
        QVERIFY(picker != nullptr);
        QVERIFY(picker->isVisible());

        // Modal child dialog / file chooser focus handoff must NOT dismiss the picker.
        bool callbackRan = false;
        bool visibleInsideCallback = false;
        picker->setDeleteConfirmCallback([&](const QString &, int) {
            callbackRan = true;
            QWidget modalDummy;
            modalDummy.show();
            modalDummy.activateWindow();
            QApplication::processEvents();
            QTest::qWait(80);
            QApplication::processEvents();
            visibleInsideCallback = picker && picker->isVisible();
            modalDummy.close();
            return false;
        });
        picker->deleteCustomById(*customId);
        QApplication::processEvents();
        QTest::qWait(80);
        QVERIFY(callbackRan);
        QVERIFY(visibleInsideCallback);
        QVERIFY(picker != nullptr);
        QVERIFY(picker->isVisible());

        // Opening OptionsPanel keeps picker open; toggling Decorate closes BOTH OptionsPanel and picker.
        QVERIFY(QMetaObject::invokeMethod(&noteA, "showOptionsPanel"));
        QApplication::processEvents();
        QTest::qWait(60);
        QVERIFY(noteA.optionsPanel() != nullptr);
        QVERIFY(noteA.optionsPanel()->isVisible());
        QVERIFY(picker != nullptr);
        QVERIFY(picker->isVisible());

        emit noteA.optionsPanel()->decoratorPickerRequested();
        QApplication::processEvents();
        QVERIFY(noteA.optionsPanel() == nullptr || !noteA.optionsPanel()->isVisible());
        QTRY_VERIFY_WITH_TIMEOUT(picker.isNull() || !picker->isVisible(), 500);

        // Hiding the owner note closes any open picker cleanly (no orphan window).
        QVERIFY(QMetaObject::invokeMethod(&noteA, "showDecoratorPicker"));
        QApplication::processEvents();
        QPointer<washi::DecoratorPickerDialog> pickerAfter =
            qobject_cast<washi::DecoratorPickerDialog *>(noteA.decoratorPicker());
        QVERIFY(pickerAfter != nullptr);
        QVERIFY(pickerAfter->isVisible());

        noteA.hide();
        QApplication::processEvents();
        QTRY_VERIFY_WITH_TIMEOUT(pickerAfter.isNull() || !pickerAfter->isVisible(), 500);

        noteA.close();
        QApplication::processEvents();
        washi::StickyNote::setDecoratorPickerFactory(nullptr);

        // Left / Right arrow keys move keyboard focus between thumbnail cards & scroll into view.
        washi::DecoratorPickerDialog arrowPicker(QStringLiteral("bonsai"));
        arrowPicker.show();
        arrowPicker.activateWindow();
        QApplication::processEvents();

        const auto cards = arrowPicker.thumbnailCards();
        QVERIFY(cards.size() >= 4);
        washi::focus_ring::setKeyboardNavigation(true);
        cards.at(0)->setFocus(Qt::TabFocusReason);
        QApplication::processEvents();
        QVERIFY(cards.at(0)->hasFocus());

        QTest::keyClick(cards.at(0), Qt::Key_Right);
        QApplication::processEvents();
        QVERIFY(cards.at(1)->hasFocus());
        QVERIFY(washi::focus_ring::isFocusVisible(cards.at(1)));

        QTest::keyClick(cards.at(1), Qt::Key_Right);
        QApplication::processEvents();
        QVERIFY(cards.at(2)->hasFocus());

        QTest::keyClick(cards.at(2), Qt::Key_Left);
        QApplication::processEvents();
        QVERIFY(cards.at(1)->hasFocus());

        // Move focus through the end of the carousel and verify the last card scrolls into view.
        for (int i = 1; i < cards.size() - 1; ++i) {
            QTest::keyClick(cards.at(i), Qt::Key_Right);
            QApplication::processEvents();
        }
        QVERIFY(cards.last()->hasFocus());
        QScrollArea *scrollArea = arrowPicker.previewScrollArea();
        QVERIFY(scrollArea != nullptr);
        const QRect lastInViewport(
            cards.last()->mapTo(scrollArea->viewport(), QPoint(0, 0)),
            cards.last()->size());
        QVERIFY(scrollArea->viewport()->rect().contains(lastInViewport));

        arrowPicker.close();
        QApplication::processEvents();
        db->deleteNote(QStringLiteral("modal-guard-db-note"));
        QVERIFY(washi::decorators::deleteCustomDecorator(*customId));
    }

    void slidersJumpToClickedTrackPositionAndDoNotDragDialog() {
        washi::DecoratorPickerDialog picker(QStringLiteral("bonsai"), 0.35, 0.85);
        picker.move(100, 100);
        picker.show();
        QApplication::processEvents();

        QSlider *sizeSlider = picker.sizeSlider();
        QSlider *opacitySlider = picker.opacitySlider();
        QVERIFY(sizeSlider != nullptr);
        QVERIFY(opacitySlider != nullptr);
        QCOMPARE(sizeSlider->cursor().shape(), Qt::PointingHandCursor);
        QCOMPARE(opacitySlider->cursor().shape(), Qt::PointingHandCursor);

        auto *sizeValLbl = picker.findChild<QLabel *>(QStringLiteral("controlValue_resize"));
        auto *opacityValLbl = picker.findChild<QLabel *>(QStringLiteral("controlValue_opacity"));
        QVERIFY(sizeValLbl != nullptr);
        QVERIFY(opacityValLbl != nullptr);

        const QPoint initialPos = picker.pos();
        QSignalSpy configSpy(&picker, &washi::DecoratorPickerDialog::configChanged);

        // Click far ahead of 35% in the upper margin (y = 2, outside the 4 px groove).
        const QPoint aheadPt(static_cast<int>(sizeSlider->width() * 0.80), 2);
        QTest::mouseClick(sizeSlider, Qt::LeftButton, Qt::NoModifier, aheadPt);
        QApplication::processEvents();
        QVERIFY(sizeSlider->value() > 60);
        QVERIFY(qFuzzyCompare(picker.currentSize(), sizeSlider->value() / 100.0));
        QCOMPARE(sizeValLbl->text(), QStringLiteral("%1%").arg(sizeSlider->value()));
        QVERIFY(configSpy.count() >= 1);
        QCOMPARE(picker.pos(), initialPos);

        // Click far behind in the lower margin (y = height - 2, outside the 4 px groove).
        const QPoint behindPt(
            static_cast<int>(sizeSlider->width() * 0.15), sizeSlider->height() - 2);
        QTest::mouseClick(sizeSlider, Qt::LeftButton, Qt::NoModifier, behindPt);
        QApplication::processEvents();
        QVERIFY(sizeSlider->value() < 30);
        QVERIFY(qFuzzyCompare(picker.currentSize(), sizeSlider->value() / 100.0));
        QCOMPARE(sizeValLbl->text(), QStringLiteral("%1%").arg(sizeSlider->value()));
        QCOMPARE(picker.pos(), initialPos);

        // Press on opacity track (off-groove) and drag continuously.
        const QPoint opPressPt(static_cast<int>(opacitySlider->width() * 0.30), 2);
        QTest::mousePress(opacitySlider, Qt::LeftButton, Qt::NoModifier, opPressPt);
        QApplication::processEvents();
        QVERIFY(opacitySlider->isSliderDown());
        QVERIFY(opacitySlider->value() < 50);

        const QPoint opDragPt(
            static_cast<int>(opacitySlider->width() * 0.70), opacitySlider->height() - 2);
        QMouseEvent opMoveEvt(
            QEvent::MouseMove,
            QPointF(opDragPt),
            QPointF(opacitySlider->mapToGlobal(opDragPt)),
            Qt::LeftButton,
            Qt::LeftButton,
            Qt::NoModifier);
        QCoreApplication::sendEvent(opacitySlider, &opMoveEvt);
        QTest::mouseRelease(opacitySlider, Qt::LeftButton, Qt::NoModifier, opDragPt);
        QApplication::processEvents();

        QVERIFY(!opacitySlider->isSliderDown());
        QVERIFY(opacitySlider->value() > 55);
        QVERIFY(qFuzzyCompare(picker.currentOpacity(), opacitySlider->value() / 100.0));
        QCOMPARE(opacityValLbl->text(), QStringLiteral("%1%").arg(opacitySlider->value()));
        QCOMPARE(picker.pos(), initialPos);

        // Turning decoration off disables both sliders and strips active green pixels.
        picker.selectDecorator(QStringLiteral("none"));
        QApplication::processEvents();
        QVERIFY(!sizeSlider->isEnabled());
        QVERIFY(!opacitySlider->isEnabled());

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
        QVERIFY(!hasGreenDominantPixel(sizeSlider->grab().toImage()));
        QVERIFY(!hasGreenDominantPixel(opacitySlider->grab().toImage()));

        picker.close();
        QApplication::processEvents();
    }

    void anchorGridDisabledStylingRadioSemanticsAndKeyboardNavigation() {
        washi::DecoratorPickerDialog picker(
            QStringLiteral("bonsai"), 0.35, 0.85, QStringLiteral("bottom_right"));
        picker.show();
        picker.activateWindow();
        QApplication::processEvents();

        auto anchorBtn = [&](const QString &id) -> QPushButton * {
            const auto it = picker.anchorButtons().find(id);
            return (it != picker.anchorButtons().end()) ? it->second : nullptr;
        };

        QCOMPARE(picker.anchorButtons().size(), std::size_t{9});
        for (const auto &[aid, btn] : picker.anchorButtons()) {
            QVERIFY(btn != nullptr);
            QVERIFY(btn->isCheckable());
            QCOMPARE(btn->cursor().shape(), Qt::PointingHandCursor);
            QCOMPARE(btn->isChecked(), aid == QStringLiteral("bottom_right"));
        }

        auto *anchorValLbl = picker.findChild<QLabel *>(QStringLiteral("controlValue_anchor"));
        QVERIFY(anchorValLbl != nullptr);
        QCOMPARE(anchorValLbl->text(), QStringLiteral("Bottom-Right"));

        QSignalSpy configSpy(&picker, &washi::DecoratorPickerDialog::configChanged);

        // 1. Clicking an already-selected anchor cell keeps it checked and emits no duplicate configChanged.
        QPushButton *brBtn = anchorBtn(QStringLiteral("bottom_right"));
        QVERIFY(brBtn != nullptr);
        QTest::mouseClick(brBtn, Qt::LeftButton);
        QApplication::processEvents();
        QVERIFY(brBtn->isChecked());
        QCOMPARE(picker.currentAnchor(), QStringLiteral("bottom_right"));
        QCOMPARE(configSpy.count(), 0);

        // 2. Clicking another anchor switches selection exclusively and updates label + emits configChanged once.
        QPushButton *centerBtn = anchorBtn(QStringLiteral("center"));
        QVERIFY(centerBtn != nullptr);
        QTest::mouseClick(centerBtn, Qt::LeftButton);
        QApplication::processEvents();
        QVERIFY(centerBtn->isChecked());
        QVERIFY(centerBtn->hasFocus());
        QVERIFY(!washi::focus_ring::isFocusVisible(centerBtn));
        QVERIFY(!brBtn->isChecked());
        QCOMPARE(picker.currentAnchor(), QStringLiteral("center"));
        QCOMPARE(anchorValLbl->text(), QStringLiteral("Center (Watermark)"));
        QCOMPARE(configSpy.count(), 1);
        configSpy.clear();

        // 3. 2D arrow-key navigation, boundary clamping, Home/End, Return/Enter/Space, and AC-032 focus ring.
        picker.closeButton()->setFocus(Qt::OtherFocusReason);
        QApplication::processEvents();
        centerBtn->setFocus(Qt::TabFocusReason);
        QApplication::processEvents();
        QVERIFY(washi::focus_ring::isFocusVisible(centerBtn));

        QTest::keyClick(centerBtn, Qt::Key_Left);
        QApplication::processEvents();
        QPushButton *mlBtn = anchorBtn(QStringLiteral("middle_left"));
        QVERIFY(mlBtn != nullptr);
        QVERIFY(mlBtn->hasFocus());
        QVERIFY(washi::focus_ring::isFocusVisible(mlBtn));
        QVERIFY(mlBtn->isChecked());
        QCOMPARE(picker.currentAnchor(), QStringLiteral("middle_left"));
        QCOMPARE(configSpy.count(), 1);

        QTest::keyClick(mlBtn, Qt::Key_Up);
        QApplication::processEvents();
        QPushButton *tlBtn = anchorBtn(QStringLiteral("top_left"));
        QVERIFY(tlBtn != nullptr);
        QVERIFY(tlBtn->hasFocus());
        QVERIFY(tlBtn->isChecked());
        QCOMPARE(picker.currentAnchor(), QStringLiteral("top_left"));
        QCOMPARE(configSpy.count(), 2);

        // Boundary clamp at top_left (Up and Left stay on top_left without emitting extra changes).
        QTest::keyClick(tlBtn, Qt::Key_Up);
        QTest::keyClick(tlBtn, Qt::Key_Left);
        QApplication::processEvents();
        QVERIFY(tlBtn->hasFocus());
        QVERIFY(tlBtn->isChecked());
        QCOMPARE(picker.currentAnchor(), QStringLiteral("top_left"));
        QCOMPARE(configSpy.count(), 2);

        QTest::keyClick(tlBtn, Qt::Key_Right);
        QApplication::processEvents();
        QPushButton *tcBtn = anchorBtn(QStringLiteral("top_center"));
        QVERIFY(tcBtn != nullptr);
        QVERIFY(tcBtn->hasFocus());
        QCOMPARE(picker.currentAnchor(), QStringLiteral("top_center"));

        QTest::keyClick(tcBtn, Qt::Key_Down);
        QApplication::processEvents();
        QVERIFY(centerBtn->hasFocus());
        QCOMPARE(picker.currentAnchor(), QStringLiteral("center"));

        QTest::keyClick(centerBtn, Qt::Key_End);
        QApplication::processEvents();
        QVERIFY(brBtn->hasFocus());
        QCOMPARE(picker.currentAnchor(), QStringLiteral("bottom_right"));

        QTest::keyClick(brBtn, Qt::Key_Home);
        QApplication::processEvents();
        QVERIFY(tlBtn->hasFocus());
        QCOMPARE(picker.currentAnchor(), QStringLiteral("top_left"));

        // Return, Enter, and Space activate a Tab-focused unselected cell.
        QPushButton *bcBtn = anchorBtn(QStringLiteral("bottom_center"));
        QVERIFY(bcBtn != nullptr);
        bcBtn->setFocus(Qt::TabFocusReason);
        QApplication::processEvents();
        QTest::keyClick(bcBtn, Qt::Key_Return);
        QApplication::processEvents();
        QCOMPARE(picker.currentAnchor(), QStringLiteral("bottom_center"));
        QVERIFY(bcBtn->isChecked());

        QPushButton *trBtn = anchorBtn(QStringLiteral("top_right"));
        QVERIFY(trBtn != nullptr);
        trBtn->setFocus(Qt::TabFocusReason);
        QApplication::processEvents();
        QTest::keyClick(trBtn, Qt::Key_Enter);
        QApplication::processEvents();
        QCOMPARE(picker.currentAnchor(), QStringLiteral("top_right"));
        QVERIFY(trBtn->isChecked());

        QPushButton *blBtn = anchorBtn(QStringLiteral("bottom_left"));
        QVERIFY(blBtn != nullptr);
        blBtn->setFocus(Qt::TabFocusReason);
        QApplication::processEvents();
        QTest::keyClick(blBtn, Qt::Key_Space);
        QApplication::processEvents();
        QCOMPARE(picker.currentAnchor(), QStringLiteral("bottom_left"));
        QVERIFY(blBtn->isChecked());

        // Escape on a focused anchor cell still closes the picker dialog.
        QTest::keyClick(blBtn, Qt::Key_Escape);
        QApplication::processEvents();
        QVERIFY(!picker.isVisible());

        // 4. Disabled state styling across anchor cells, header value labels, and flip buttons.
        washi::DecoratorPickerDialog disabledPicker(
            QStringLiteral("bonsai"), 0.35, 0.85, QStringLiteral("center"), true, false);
        disabledPicker.show();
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

        QPushButton *enabledCenter =
            disabledPicker.anchorButtons().at(QStringLiteral("center"));
        QPushButton *enabledTopLeft =
            disabledPicker.anchorButtons().at(QStringLiteral("top_left"));
        auto *dAnchorVal =
            disabledPicker.findChild<QLabel *>(QStringLiteral("controlValue_anchor"));
        auto *dSizeVal =
            disabledPicker.findChild<QLabel *>(QStringLiteral("controlValue_resize"));
        auto *dOpacityVal =
            disabledPicker.findChild<QLabel *>(QStringLiteral("controlValue_opacity"));
        QVERIFY(enabledCenter != nullptr);
        QVERIFY(enabledTopLeft != nullptr);
        QVERIFY(dAnchorVal != nullptr);
        QVERIFY(dSizeVal != nullptr);
        QVERIFY(dOpacityVal != nullptr);

        QVERIFY(hasGreenDominantPixel(enabledCenter->grab().toImage()));
        QVERIFY(hasGreenDominantPixel(dAnchorVal->grab().toImage()));
        QVERIFY(hasGreenDominantPixel(disabledPicker.flipHButton()->grab().toImage()));

        disabledPicker.selectDecorator(QStringLiteral("none"));
        QApplication::processEvents();

        for (const auto &[aid, btn] : disabledPicker.anchorButtons()) {
            QVERIFY(!btn->isEnabled());
            QVERIFY(btn->styleSheet().contains(QStringLiteral("QPushButton#anchorCellBtn:disabled")));
            QCOMPARE(btn->isChecked(), aid == QStringLiteral("center"));
        }
        QVERIFY(!disabledPicker.flipHButton()->isEnabled());
        QVERIFY(!disabledPicker.flipVButton()->isEnabled());
        QVERIFY(disabledPicker.flipHButton()->styleSheet().contains(
            QStringLiteral("QPushButton#flipHBtn:disabled")));

        const QImage disabledCenterImg = enabledCenter->grab().toImage();
        const QImage disabledTopLeftImg = enabledTopLeft->grab().toImage();
        QVERIFY(!hasGreenDominantPixel(disabledCenterImg));
        QVERIFY(!hasGreenDominantPixel(disabledTopLeftImg));

        const QColor selDisabledBg = disabledCenterImg.pixelColor(3, 3);
        const QColor unselDisabledBg = disabledTopLeftImg.pixelColor(3, 3);
        QVERIFY(selDisabledBg.lightness() > unselDisabledBg.lightness());

        QVERIFY(!hasGreenDominantPixel(dAnchorVal->grab().toImage()));
        QVERIFY(!hasGreenDominantPixel(dSizeVal->grab().toImage()));
        QVERIFY(!hasGreenDominantPixel(dOpacityVal->grab().toImage()));
        QCOMPARE(
            dAnchorVal->palette().color(QPalette::Disabled, QPalette::WindowText).name(),
            QStringLiteral("#757575"));
        QVERIFY(!hasGreenDominantPixel(disabledPicker.flipHButton()->grab().toImage()));
        QVERIFY(!hasGreenDominantPixel(disabledPicker.flipVButton()->grab().toImage()));

        // Clicking a disabled anchor button does nothing.
        QTest::mouseClick(enabledTopLeft, Qt::LeftButton);
        QApplication::processEvents();
        QCOMPARE(disabledPicker.currentAnchor(), QStringLiteral("center"));

        disabledPicker.close();
        QApplication::processEvents();
    }

private:
    QTemporaryDir m_tempDir;
};

QTEST_MAIN(DecoratorPickerTest)
#include "test_decorator_picker.moc"
