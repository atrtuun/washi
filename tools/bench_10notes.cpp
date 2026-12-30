#include "app_identity.h"
#include "collapsed_circle.h"
#include "config.h"
#include "focus_ring.h"
#include "note_window.h"
#include "sni_suppressor.h"
#include "storage.h"
#include "theme.h"
#include "utils.h"
#include "xcursor.h"
#include "xwm.h"

#include <QApplication>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QEvent>
#include <QObject>
#include <QSet>
#include <QSystemTrayIcon>
#include <QTimer>

#include <chrono>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;

double elapsedMs(Clock::time_point start, Clock::time_point end) {
    return std::chrono::duration<double, std::milli>(end - start).count();
}

double readProcKbValue(const char *path, const std::string &prefix) {
    std::ifstream in(path);
    std::string line;
    while (std::getline(in, line)) {
        if (line.rfind(prefix, 0) == 0) {
            std::istringstream iss(line.substr(prefix.size()));
            double kb = 0.0;
            if (iss >> kb) {
                return kb / 1024.0;
            }
        }
    }
    return 0.0;
}

class PaintTracker : public QObject {
public:
    PaintTracker(Clock::time_point t0, int targetCount, QObject *parent = nullptr)
        : QObject(parent), m_t0(t0), m_targetCount(targetCount) {}

    void watch(QWidget *window) {
        if (!window) {
            return;
        }
        m_targets.insert(window);
        window->installEventFilter(this);
    }

    bool allPainted() const noexcept {
        return m_painted.size() >= m_targetCount;
    }

    double firstPaintMs() const noexcept { return m_firstPaintMs; }
    double allPaintedMs() const noexcept { return m_allPaintedMs; }

    void setOnAllPainted(std::function<void()> cb) { m_onAllPainted = std::move(cb); }

protected:
    bool eventFilter(QObject *obj, QEvent *event) override {
        if (event->type() == QEvent::Paint) {
            auto *w = qobject_cast<QWidget *>(obj);
            if (w && m_targets.contains(w) && !m_painted.contains(w)) {
                m_painted.insert(w);
                const double ms = elapsedMs(m_t0, Clock::now());
                if (m_firstPaintMs < 0.0) {
                    m_firstPaintMs = ms;
                }
                if (m_painted.size() >= m_targetCount && m_allPaintedMs < 0.0) {
                    m_allPaintedMs = ms;
                    if (m_onAllPainted) {
                        QTimer::singleShot(0, this, m_onAllPainted);
                    }
                }
            }
        }
        return QObject::eventFilter(obj, event);
    }

private:
    Clock::time_point m_t0;
    int m_targetCount = 0;
    QSet<QWidget *> m_targets;
    QSet<QWidget *> m_painted;
    double m_firstPaintMs = -1.0;
    double m_allPaintedMs = -1.0;
    std::function<void()> m_onAllPainted;
};

}  // namespace

int main(int argc, char *argv[]) {
    const Clock::time_point t0 = Clock::now();

    ::setenv("QT_QPA_PLATFORM", "xcb", 1);
    ::setenv("QT_QPA_PLATFORMTHEME", "generic", 0);

    (void)washi::xcursor::adoptSessionCursor(false);
    const double xcursorMs = elapsedMs(t0, Clock::now());

    QApplication app(argc, argv);
    washi::initializeApplication(
        app,
        QString::fromLatin1(washi::config::kOrgName),
        QString::fromLatin1(washi::config::kAppName),
        QString::fromLatin1(washi::config::kDisplayName),
        QString::fromLatin1(washi::config::kDesktopFileName));
    app.setQuitOnLastWindowClosed(false);
    washi::theme::install(app);
    washi::focus_ring::install(app);
    const double qappReadyMs = elapsedMs(t0, Clock::now());

    QCommandLineParser parser;
    QCommandLineOption dbOption(
        QStringLiteral("db"), QStringLiteral("SQLite notes database path"), QStringLiteral("path"));
    parser.addOption(dbOption);
    parser.process(app);
    const QString dbPath = parser.value(dbOption);
    if (dbPath.isEmpty()) {
        std::cerr << "Error: --db <path> is required\n";
        return 1;
    }

    QSystemTrayIcon trayIcon;
    trayIcon.setIcon(washi::utils::createTrayIcon());
    if (QSystemTrayIcon::isSystemTrayAvailable()) {
        trayIcon.show();
        washi::sni::installSniActivationSuppressor();
    }

    auto db = std::make_shared<washi::storage::NoteDatabase>(dbPath);
    washi::storage::setDb(db);
    const QList<washi::storage::NoteRecord> records =
        db->getAllNotes(washi::config::kStartupRestoreNoteLimit, true);
    if (records.isEmpty()) {
        std::cerr << "Error: no open notes found in " << dbPath.toStdString() << "\n";
        return 1;
    }

    PaintTracker tracker(t0, static_cast<int>(records.size()));
    std::vector<std::unique_ptr<washi::StickyNote>> notes;
    notes.reserve(static_cast<std::size_t>(records.size()));

    const auto settings = washi::appSettings();
    const int cachedFontSize = washi::config::clampNoteFontSize(
        settings->value(QString::fromLatin1(washi::config::kSettingNoteFontSize), washi::config::kFontSize)
            .toInt());
    const bool cachedAutoCollapse = settings->value(
        QString::fromLatin1(washi::config::kSettingAutoCollapseOnBlur),
        washi::config::kDefaultAutoCollapseOnBlur).toBool();
    const bool cachedHideFromDock =
        settings->value(QString::fromLatin1(washi::config::kSettingHideFromDock), false).toBool() &&
        QSystemTrayIcon::isSystemTrayAvailable() && washi::xwm::isXcbPlatform();

    {
        washi::xwm::ScopedPrepareBatch batch;
        for (const auto &rec : records) {
            washi::StickyNoteInit init;
            init.noteId = rec.id;
            init.content = rec.content;
            init.geometryData = rec.geometry;
            init.theme = rec.theme;
            init.collapsed = rec.collapsed;
            init.title = rec.title;
            init.lastEdited = rec.lastEdited;
            init.pinned = rec.pinned;
            init.hideFromDock = cachedHideFromDock;
            init.decorated = rec.decorated;
            init.decoratorSize = rec.decoratorSize;
            init.decoratorOpacity = rec.decoratorOpacity;
            init.decoratorAnchor = rec.decoratorAnchor;
            init.decoratorFlipH = rec.decoratorFlipH;
            init.decoratorFlipV = rec.decoratorFlipV;
            init.expandedWidth = rec.expandedWidth;
            init.expandedHeight = rec.expandedHeight;
            init.keepOnDesktop = rec.keepOnDesktop;
            init.autoCollapseOnBlur = cachedAutoCollapse;
            init.alreadyOpenInDb = true;
            init.noteFontSize = cachedFontSize;

            auto note = std::make_unique<washi::StickyNote>(init);
            tracker.watch(note->activeWindow());
            notes.push_back(std::move(note));
        }
    }
    {
        washi::xwm::ScopedQuietMapBatch quietBatch;
        for (const auto &note : notes) {
            note->present(false, false);
        }
    }
    washi::xwm::endStartupNotification();
    const double trayInitEndMs = elapsedMs(t0, Clock::now());

    int exitCode = 0;
    QTimer watchdog;
    watchdog.setSingleShot(true);
    watchdog.setInterval(10000);
    QObject::connect(&watchdog, &QTimer::timeout, &app, [&]() {
        std::cerr << "Timeout: not all note windows painted within 10s\n";
        exitCode = 2;
        app.quit();
    });
    watchdog.start();

    auto finish = [&]() {
        watchdog.stop();

        const double vmRss = readProcKbValue("/proc/self/status", "VmRSS:");
        const double rssAnon = readProcKbValue("/proc/self/status", "RssAnon:");
        const double rssFile = readProcKbValue("/proc/self/status", "RssFile:");
        const double rssShmem = readProcKbValue("/proc/self/status", "RssShmem:");
        const double pss = readProcKbValue("/proc/self/smaps_rollup", "Pss:");

        const QWidgetList allWidgets = QApplication::allWidgets();
        int qssCount = 0;
        int nativeCount = 0;
        for (const QWidget *w : allWidgets) {
            if (!w->styleSheet().isEmpty()) {
                ++qssCount;
            }
            if (w->testAttribute(Qt::WA_WState_Created) && w->internalWinId() != 0) {
                ++nativeCount;
            }
        }

        std::cout << std::fixed << std::setprecision(1)
                  << "BENCH_10NOTES"
                  << " notes=" << notes.size()
                  << " xcursor_ms=" << xcursorMs
                  << " qapp_ready_ms=" << qappReadyMs
                  << " tray_init_end_ms=" << trayInitEndMs
                  << " first_window_paint_ms=" << tracker.firstPaintMs()
                  << " all_windows_first_painted_ms=" << tracker.allPaintedMs()
                  << " VmRSS_MiB=" << vmRss
                  << " Pss_MiB=" << pss
                  << " RssAnon_MiB=" << rssAnon
                  << " RssFile_MiB=" << rssFile
                  << " RssShmem_MiB=" << rssShmem
                  << " widgets_total=" << allWidgets.size()
                  << " widgets_qss=" << qssCount
                  << " widgets_native=" << nativeCount
                  << std::endl;

        app.setProperty("is_quitting", true);
        trayIcon.hide();
        notes.clear();
        washi::storage::setDb(nullptr);
        washi::xwm::closeCachedDisplay();
        app.quit();
    };

    tracker.setOnAllPainted(finish);

    if (tracker.allPainted()) {
        QTimer::singleShot(0, &tracker, finish);
    }

    const int rc = app.exec();
    return exitCode != 0 ? exitCode : rc;
}
