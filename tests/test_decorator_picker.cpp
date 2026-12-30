#include <QApplication>
#include <QFileInfo>
#include <QImage>
#include <QLabel>
#include <QPointer>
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
#include "note_decorator.h"
#include "note_window.h"
#include "storage.h"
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
        washi::storage::setDb(std::make_shared<washi::storage::NoteDatabase>(
            m_tempDir.filePath(QStringLiteral("notes.db"))));
    }

    void cleanupTestCase() {
        washi::StickyNote::setDecoratorPickerFactory(nullptr);
        washi::storage::setDb(nullptr);
    }

    void populatesThumbnailsAndChangesConfig() {
        washi::DecoratorPickerDialog picker(
            QStringLiteral("autumn"), 0.40, 0.75, QStringLiteral("top_left"), true, false);
        QCOMPARE(picker.currentDecorator(), QStringLiteral("autumn"));
        QCOMPARE(picker.currentAnchor(), QStringLiteral("top_left"));
        QVERIFY(qFuzzyCompare(picker.currentSize(), 0.40));
        QVERIFY(qFuzzyCompare(picker.currentOpacity(), 0.75));
        QVERIFY(picker.currentFlipH());
        QVERIFY(!picker.currentFlipV());

        const auto cards = picker.thumbnailCards();
        QVERIFY(cards.size() >= 3);
        bool foundAutumnSelected = false;
        for (const auto *card : cards) {
            if (card->decoratorId() == QStringLiteral("autumn")) {
                foundAutumnSelected = card->isSelected();
            }
        }
        QVERIFY(foundAutumnSelected);

        QSignalSpy selectedSpy(&picker, &washi::DecoratorPickerDialog::decoratorSelected);
        QSignalSpy configSpy(&picker, &washi::DecoratorPickerDialog::configChanged);

        picker.selectDecorator(QStringLiteral("lamp"));
        QCOMPARE(picker.currentDecorator(), QStringLiteral("lamp"));
        QVERIFY(!picker.currentFlipH());
        QVERIFY(!picker.currentFlipV());
        QCOMPARE(selectedSpy.count(), 1);
        QCOMPARE(selectedSpy.takeFirst().at(0).toString(), QStringLiteral("lamp"));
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

        picker.selectDecorator(QStringLiteral("vases"));
        QVERIFY(picker.sizeSlider()->isEnabled());
        picker.offButton()->click();
        QCOMPARE(picker.currentDecorator(), QStringLiteral("none"));
        QVERIFY(!picker.sizeSlider()->isEnabled());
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

        picker->selectDecorator(QStringLiteral("lamp"));
        QCOMPARE(note.decoratorType(), QStringLiteral("lamp"));

        picker->close();
        QApplication::processEvents();
        note.close();
        QApplication::processEvents();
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

        washi::DecoratorPickerDialog picker(QStringLiteral("vases"));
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
            if (!card || card->decoratorId() == QStringLiteral("vases")) {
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
                QStringLiteral("vases"),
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

        const QString vasesPath =
            washi::decorators::getDecoratorImagePath(QStringLiteral("vases"));
        const QString vasesThumbPath =
            washi::decorators::cachedDecoratorThumbnailPath(vasesPath, 56);
        QVERIFY(!vasesThumbPath.isEmpty());

        washi::DecoratorPickerDialog picker(QStringLiteral("vases"));
        const auto cards = picker.thumbnailCards();
        QVERIFY(cards.size() >= 13);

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

private:
    QTemporaryDir m_tempDir;
};

QTEST_MAIN(DecoratorPickerTest)
#include "test_decorator_picker.moc"
