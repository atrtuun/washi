#include <QTemporaryDir>
#include <QtTest>

#include "app_identity.h"
#include "config.h"
#include "whats_new.h"

class ConfigIdentityTest : public QObject {
    Q_OBJECT

private slots:
    void themesAndClampingDefaults() {
        const auto &t = washi::config::themes();
        QCOMPARE(t.size(), 7);
        QCOMPARE(t.first().id, QStringLiteral("yellow"));
        QCOMPARE(t.last().id, QStringLiteral("charcoal"));
        QCOMPARE(t.last().bg, QStringLiteral("#2E3436"));
        QCOMPARE(t.last().title, QStringLiteral("#2C2C2C"));
        QCOMPARE(t.last().text, QStringLiteral("#C9CDC6"));

        QCOMPARE(washi::config::themeByName(QStringLiteral("unknown")).id, QStringLiteral("yellow"));
        QCOMPARE(washi::config::clampNoteFontSize(2), 8);
        QCOMPARE(washi::config::clampNoteFontSize(99), 24);
        QCOMPARE(washi::config::clampNoteFontSizeVariant(QVariant("bad")), 12);
        QCOMPARE(washi::config::clampNoteFontSizeVariant(QVariant(16)), 16);

        QCOMPARE(QString::fromLatin1(washi::config::kDefaultDecorator), QStringLiteral("none"));
        QVERIFY(!washi::config::kDefaultNoteDecorated);
        const auto &presets = washi::config::decoratorPresets();
        QCOMPARE(presets.size(), 6);
        QCOMPARE(presets.first().id, QStringLiteral("bonsai"));
        QCOMPARE(presets.last().id, QStringLiteral("none"));
        QCOMPARE(washi::config::normalizeDecoratorId(QStringLiteral("1")), QStringLiteral("bonsai"));
        QCOMPARE(washi::config::normalizeDecoratorId(QStringLiteral("true")), QStringLiteral("bonsai"));
        QCOMPARE(washi::config::normalizeDecoratorId(QStringLiteral("2")), QStringLiteral("checklist"));
        QCOMPARE(washi::config::normalizeDecoratorId(QStringLiteral("3")), QStringLiteral("folder"));
        QCOMPARE(washi::config::normalizeDecoratorId(QStringLiteral("4")), QStringLiteral("sparkle_jar"));
        QCOMPARE(washi::config::normalizeDecoratorId(QStringLiteral("5")), QStringLiteral("megaphone_cat"));
        QCOMPARE(washi::config::normalizeDecoratorId(QStringLiteral("off")), QStringLiteral("none"));
        QCOMPARE(washi::config::shortcut(QStringLiteral("new_note")), QStringLiteral("Ctrl+N"));
        QCOMPARE(washi::config::shortcutReference().size(), 3);
    }

    void appIdentityGuardsAndSettings() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        qputenv("XDG_CONFIG_HOME", tmp.path().toUtf8());

        bool threw = false;
        try {
            washi::currentApplication();
        } catch (const std::runtime_error &) {
            threw = true;
        }
        QVERIFY(threw);

        washi::initializeApplication(
            *qGuiApp,
            QString::fromLatin1(washi::config::kOrgName),
            QStringLiteral("washi-test"),
            QStringLiteral("Washi Test"),
            QStringLiteral("washi-test"));

        auto *app = washi::currentApplication();
        QCOMPARE(app->organizationName(), QStringLiteral("washi"));
        QCOMPARE(app->applicationName(), QStringLiteral("washi-test"));

        auto settings = washi::appSettings();
        settings->setValue(QStringLiteral("probe"), 42);
        settings->sync();
        QCOMPARE(washi::appSettings()->value(QStringLiteral("probe")).toInt(), 42);
    }

    void whatsNewBehavior() {
        QMap<QString, washi::whats_new::Release> releases;
        releases.insert(QStringLiteral("1.1.0"), {QStringLiteral("OneOne"), QStringLiteral("<p>A</p>")});
        releases.insert(QStringLiteral("1.2.0"), {QStringLiteral("OneTwo"), QStringLiteral("<p>B</p>")});

        QVERIFY(!washi::whats_new::pending(QStringLiteral("1.2.0"), QStringLiteral("1.2.0"), releases).has_value());
        QVERIFY(!washi::whats_new::pending(QStringLiteral("bad"), QStringLiteral("1.2.0"), releases).has_value());

        const auto single = washi::whats_new::pending(QStringLiteral("1.1.0"), QStringLiteral("1.2.0"), releases);
        QVERIFY(single.has_value());
        QCOMPARE(single->title, QStringLiteral("OneTwo"));

        const auto multi = washi::whats_new::pending(std::nullopt, QStringLiteral("1.2.0"), releases);
        QVERIFY(multi.has_value());
        QCOMPARE(multi->title, QStringLiteral("OneTwo"));
        QVERIFY(multi->body.contains(QStringLiteral("OneOne")));
        QVERIFY(multi->body.contains(QStringLiteral("OneTwo")));
    }
};

QTEST_MAIN(ConfigIdentityTest)
#include "test_config_identity.moc"
