#include "tray_manager.h"

#include "app_identity.h"
#include "autostart.h"
#include "config.h"
#include "decorator_picker.h"
#include "dialogs.h"
#include "notes_list.h"
#include "note_window.h"
#include "sni_suppressor.h"
#include "storage.h"
#include "theme.h"
#include "utils.h"
#include "version.h"
#include "whats_new.h"
#include "widgets.h"
#include "xwm.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusServiceWatcher>
#include <QDBusVariant>
#include <QGuiApplication>
#include <QIcon>

#include <algorithm>
#include <iostream>
#include <vector>

namespace washi {

namespace {

constexpr int kAnnouncementWidth = 460;
constexpr int kAnnouncementHeight = 380;
constexpr int kDbusTrayProbeTimeoutMs = 500;
constexpr int kWatcherHostRetryIntervalMs = 250;
constexpr int kWatcherHostRetryCount = 20;

SystemTrayProbeState probeSystemTray(bool xcbAvailable) {
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (bus.isConnected()) {
        if (QDBusConnectionInterface *iface = bus.interface();
            iface && iface->isServiceRegistered(QStringLiteral("org.kde.StatusNotifierWatcher"))) {
            QDBusMessage call = QDBusMessage::createMethodCall(
                QStringLiteral("org.kde.StatusNotifierWatcher"),
                QStringLiteral("/StatusNotifierWatcher"),
                QStringLiteral("org.freedesktop.DBus.Properties"),
                QStringLiteral("Get"));
            call << QStringLiteral("org.kde.StatusNotifierWatcher")
                 << QStringLiteral("IsStatusNotifierHostRegistered");
            const QDBusMessage reply = bus.call(call, QDBus::Block, kDbusTrayProbeTimeoutMs);
            if (reply.type() == QDBusMessage::ReplyMessage && !reply.arguments().isEmpty()) {
                const QVariant arg = reply.arguments().first();
                const bool hostRegistered = arg.canConvert<QDBusVariant>()
                                              ? arg.value<QDBusVariant>().variant().toBool()
                                              : arg.toBool();
                if (hostRegistered) {
                    return SystemTrayProbeState::SniReady;
                }
            }
        }
    }
    if (xcbAvailable && xwm::hasX11SystemTray()) {
        return SystemTrayProbeState::XEmbedReady;
    }
    return SystemTrayProbeState::Unavailable;
}

}  // namespace

TrayManager::TrayManager(QApplication &app, const TrayManagerOptions &opts)
    : QObject(&app),
      m_app(app),
      m_startupAction(opts.startupAction),
      m_defaultAutostartEnabled(opts.defaultAutostartEnabled),
      m_trayAvailable(opts.trayAvailableOverride.value_or(false)),
      m_xcbAvailable(opts.xcbAvailableOverride.value_or(app.platformName() == QLatin1String("xcb"))),
      m_whatsNewReleasesOverride(opts.whatsNewReleasesOverride),
      m_trayProbeOverride(opts.trayProbeOverride),
      m_autostartTrayWaitTimeoutMs(std::max(0, opts.autostartTrayWaitTimeoutMs)),
      m_autostartTrayPollIntervalMs(std::max(10, opts.autostartTrayPollIntervalMs)),
      m_autostartXEmbedDeferMs(std::max(0, opts.autostartXEmbedDeferMs)) {
    if (!opts.trayAvailableOverride.has_value()) {
        const bool isAutostart = (m_startupAction == QLatin1String("autostart"));
        const SystemTrayProbeState probe = probeCurrentSystemTray();
        if (probe == SystemTrayProbeState::SniReady) {
            m_trayAvailable = true;
        } else if (probe == SystemTrayProbeState::XEmbedReady && !isAutostart) {
            m_trayAvailable = true;
        } else if (isAutostart && m_autostartTrayWaitTimeoutMs > 0) {
            m_trayAvailable = false;
            m_waitingForAutostartTray = true;
        } else {
            m_trayAvailable = false;
            m_waitingForAutostartTray = false;
        }
    }

    QPointer<TrayManager> self(this);
    StickyNote::setDecoratorPickerFactory([self](StickyNote *note) -> QWidget * {
        if (!note) {
            return nullptr;
        }
        auto *picker = new DecoratorPickerDialog(
            note->decoratorType(),
            note->decoratorSize(),
            note->decoratorOpacity(),
            note->decoratorAnchor(),
            note->decoratorFlipH(),
            note->decoratorFlipV(),
            utils::getTheme(note->themeName()).bg);
        picker->setAttribute(Qt::WA_DeleteOnClose, true);
        picker->setOwnerNote(note);
        QObject::connect(
            picker,
            &DecoratorPickerDialog::configChanged,
            note,
            &StickyNote::onDecoratorConfigChanged);
        if (self) {
            QObject::connect(
                picker,
                &DecoratorPickerDialog::customDecoratorDeleted,
                self.data(),
                &TrayManager::handleCustomDecoratorDeleted);
        }
        return picker;
    });

    if (m_trayAvailable || m_waitingForAutostartTray) {
        m_app.setQuitOnLastWindowClosed(false);
    } else {
        m_app.setQuitOnLastWindowClosed(true);
        std::cerr << "[washi] system tray unavailable; using Notes List fallback\n";
    }

    connect(&m_app, &QCoreApplication::aboutToQuit, this, [this]() {
        if (m_skipNextAboutToQuitSave) {
            m_skipNextAboutToQuitSave = false;
            return;
        }
        saveAllNotes();
    });

    m_screenRefreshTimer = new QTimer(this);
    m_screenRefreshTimer->setSingleShot(true);
    m_screenRefreshTimer->setInterval(100);
    connect(m_screenRefreshTimer, &QTimer::timeout, this, &TrayManager::onDisplayScaleChanged);

    connect(&m_app, &QGuiApplication::screenAdded, this, [this](QScreen *scr) {
        connectScreen(scr);
    });
    for (QScreen *scr : m_app.screens()) {
        connectScreen(scr);
    }

    if (m_trayAvailable) {
        setupTrayIcon(false);
    }

    loadNotes();

    const auto settings = appSettings();
    const bool isFirstEver =
        m_openNotes.isEmpty() && !settings->value(QStringLiteral("first_launch_completed"), false).toBool();

    showWhatsNew(*settings, isFirstEver);

    if (m_openNotes.isEmpty()) {
        const bool isAutostart = (m_startupAction == QLatin1String("autostart"));
        if (isFirstEver) {
            createWelcomeNote();
            if (m_defaultAutostartEnabled) {
                try {
                    autostart::setEnabled(true);
                } catch (...) {
                }
            }
        } else if (!isAutostart) {
            if (m_startupAction == QLatin1String("notes-list")) {
                showNotesList();
            } else {
                createNewNote();
            }
        }
        settings->setValue(QStringLiteral("first_launch_completed"), true);
        settings->sync();
    } else {
        if (m_startupAction == QLatin1String("new-note")) {
            createNewNote();
        } else if (m_startupAction == QLatin1String("notes-list")) {
            showNotesList();
        }
    }

    if (autostart::isEnabled()) {
        try {
            autostart::setEnabled(true);
        } catch (...) {
        }
    }

    if (!m_trayAvailable && !m_waitingForAutostartTray) {
        showNotesList();
    }
    if (!m_trayAvailable && !opts.trayAvailableOverride.has_value()) {
        startSystemTrayWatchers();
    }
}

TrayManager::~TrayManager() {
    m_tearingDown = true;
    StickyNote::setDecoratorPickerFactory(nullptr);
    stopSystemTrayWatchers();

    if (m_screenRefreshTimer) {
        m_screenRefreshTimer->stop();
    }
    if (m_notesListWindow) {
        m_notesListWindow->close();
        delete m_notesListWindow.data();
        m_notesListWindow.clear();
    }
    if (m_preferencesWindow) {
        m_preferencesWindow->close();
        delete m_preferencesWindow.data();
        m_preferencesWindow.clear();
    }
    for (auto it = m_openNotes.begin(); it != m_openNotes.end(); ++it) {
        if (StickyNote *note = it.value().data()) {
            note->disconnect(this);
            note->discardAndClose();
        }
    }
    m_openNotes.clear();
    if (m_trayIcon) {
        m_trayIcon->hide();
    }
    if (m_menu) {
        m_menu->close();
        delete m_menu;
        m_menu = nullptr;
        m_showNoteMenu = nullptr;
    }
}

NotesListWindow *TrayManager::notesListWindow() const noexcept {
    return m_notesListWindow.data();
}

PreferencesWindow *TrayManager::preferencesWindow() const noexcept {
    return m_preferencesWindow.data();
}

bool TrayManager::hideFromDockEnabled() const {
    const auto settings = appSettings();
    if (!settings->value(QString::fromLatin1(config::kSettingHideFromDock), false).toBool()) {
        return false;
    }
    if (!m_trayAvailable) {
        return false;
    }
    return m_xcbAvailable;
}

void TrayManager::applyHideFromDock(bool hidden) {
    for (const auto &notePtr : m_openNotes) {
        if (StickyNote *note = notePtr.data()) {
            note->setHiddenFromDock(hidden);
        }
    }
}

bool TrayManager::autoCollapseEnabled() const {
    const auto settings = appSettings();
    if (!settings
             ->value(
                 QString::fromLatin1(config::kSettingAutoCollapseOnBlur),
                 config::kDefaultAutoCollapseOnBlur)
             .toBool()) {
        return false;
    }
    return m_xcbAvailable;
}

void TrayManager::applyAutoCollapseOnBlur(bool enabled) {
    const QList<QPointer<StickyNote>> snapshot = m_openNotes.values();
    for (const auto &notePtr : snapshot) {
        if (StickyNote *note = notePtr.data()) {
            note->setAutoCollapseOnBlur(enabled);
        }
    }
}

void TrayManager::applyNoteFontSize(int pointSize) {
    for (const auto &notePtr : m_openNotes) {
        if (StickyNote *note = notePtr.data()) {
            note->setNoteFontSize(pointSize);
        }
    }
}

QRect TrayManager::centeredRect(int width, int height) const {
    QScreen *scr = QGuiApplication::primaryScreen();
    if (!scr) {
        return QRect(250, 200, width, height);
    }
    const QRect avail = utils::availableScreenGeometry(scr);
    return QRect(
        avail.x() + (avail.width() - width) / 2,
        avail.y() + (avail.height() - height) / 2,
        width,
        height);
}

void TrayManager::createWelcomeNote() {
    CreateNoteOptions opts;
    opts.title = QStringLiteral("Welcome to Washi");
    opts.content = QStringLiteral(
        "<p>A few quick tips:</p>"
        "<ul>"
        "<li>Click the floating circle beside a note (or double-click the title bar) to collapse and expand</li>"
        "<li>Ctrl+B, Ctrl+I, Ctrl+U for bold, italic, underline</li>"
        "<li>Click the + button to add another note</li>"
        "<li>Click \u2022\u2022\u2022 to switch themes, keep on desktop, decorate, or delete</li>"
        "</ul>"
        "<p>Double-click the title (or press F2) to rename. Edit or delete this note whenever.</p>");
    opts.geometryData =
        utils::encodeSavedGeometry(centeredRect(kAnnouncementWidth, kAnnouncementHeight));
    createNewNote(opts);
}

void TrayManager::showWhatsNew(QSettings &settings, bool skip) {
    const QVariant rawLastSeen =
        settings.value(QString::fromLatin1(config::kSettingLastSeenVersion));
    const std::optional<QString> lastSeen =
        (rawLastSeen.isValid() && !rawLastSeen.toString().isEmpty())
            ? std::optional<QString>(rawLastSeen.toString())
            : std::nullopt;
    const QString currentVersion = QString::fromLatin1(kVersion);
    settings.setValue(QString::fromLatin1(config::kSettingLastSeenVersion), currentVersion);
    settings.sync();

    if (skip) {
        return;
    }
    const auto &releases = m_whatsNewReleasesOverride.has_value()
                               ? *m_whatsNewReleasesOverride
                               : whats_new::defaultReleases();
    const std::optional<whats_new::Release> release =
        whats_new::pending(lastSeen, currentVersion, releases);
    if (!release.has_value()) {
        return;
    }
    CreateNoteOptions opts;
    opts.title = release->title;
    opts.content = release->body;
    opts.geometryData =
        utils::encodeSavedGeometry(centeredRect(kAnnouncementWidth, kAnnouncementHeight));
    createNewNote(opts);
}

void TrayManager::connectScreen(QScreen *screen) {
    if (!screen || m_connectedScreens.contains(screen)) {
        return;
    }
    m_connectedScreens.insert(screen);
    connect(
        screen,
        &QScreen::logicalDotsPerInchChanged,
        this,
        &TrayManager::scheduleDisplayScaleRefresh);
    connect(
        screen,
        &QScreen::physicalDotsPerInchChanged,
        this,
        &TrayManager::scheduleDisplayScaleRefresh);
    connect(screen, &QScreen::geometryChanged, this, &TrayManager::scheduleDisplayScaleRefresh);
    connect(screen, &QObject::destroyed, this, [this, screen]() {
        m_connectedScreens.remove(screen);
    });
}

void TrayManager::scheduleDisplayScaleRefresh() {
    if (m_screenRefreshTimer) {
        m_screenRefreshTimer->start();
    }
}

void TrayManager::onDisplayScaleChanged() {
    const QList<QPointer<StickyNote>> snapshot = m_openNotes.values();
    for (const auto &notePtr : snapshot) {
        if (StickyNote *note = notePtr.data()) {
            note->refreshForDisplayScale();
        }
    }
    if (m_notesListWindow && m_notesListWindow->isVisible()) {
        m_notesListWindow->update();
    }
    if (m_preferencesWindow && m_preferencesWindow->isVisible()) {
        m_preferencesWindow->update();
    }
}

void TrayManager::saveAllNotes() {
    if (m_screenRefreshTimer) {
        m_screenRefreshTimer->stop();
    }
    const auto settings = appSettings();
    const bool autoDelete = settings
                                ->value(
                                    QString::fromLatin1(config::kSettingAutoDeleteEmpty),
                                    config::kDefaultAutoDeleteEmpty)
                                .toBool();
    const QList<QString> ids = m_openNotes.keys();
    for (const QString &noteId : ids) {
        StickyNote *note = m_openNotes.value(noteId).data();
        if (!note) {
            m_openNotes.remove(noteId);
            continue;
        }
        if (autoDelete && note->isEmpty()) {
            handleNoteDeletion(noteId);
        } else {
            note->save(true, true);
            storage::getDb()->setNoteOpenStatus(note->noteId(), true);
        }
    }
}

void TrayManager::dismissBusyCursor() {
    xwm::endStartupNotification();
    QTimer::singleShot(50, this, []() { xwm::endStartupNotification(); });
}

SystemTrayProbeState TrayManager::probeCurrentSystemTray() const {
    if (m_trayProbeOverride) {
        return m_trayProbeOverride();
    }
    return probeSystemTray(m_xcbAvailable);
}

void TrayManager::recheckSystemTrayAvailability() {
    checkDeferredTrayAvailability();
}

void TrayManager::startSystemTrayWatchers() {
    if (m_tearingDown || m_trayAvailable) {
        return;
    }

    if (m_waitingForAutostartTray) {
        m_autostartTrayWaitElapsed.start();
        if (!m_trayWaitDeadlineTimer) {
            m_trayWaitDeadlineTimer = new QTimer(this);
            m_trayWaitDeadlineTimer->setSingleShot(true);
            connect(
                m_trayWaitDeadlineTimer,
                &QTimer::timeout,
                this,
                &TrayManager::onAutostartTrayWaitTimedOut);
        }
        m_trayWaitDeadlineTimer->start(m_autostartTrayWaitTimeoutMs);

        if (!m_trayWaitPollTimer) {
            m_trayWaitPollTimer = new QTimer(this);
            connect(
                m_trayWaitPollTimer,
                &QTimer::timeout,
                this,
                &TrayManager::checkDeferredTrayAvailability);
        }
        m_trayWaitPollTimer->start(m_autostartTrayPollIntervalMs);
    }

    if (!m_trayProbeOverride) {
        QDBusConnection bus = QDBusConnection::sessionBus();
        if (bus.isConnected()) {
            if (!m_dbusTrayWatcher) {
                m_dbusTrayWatcher = new QDBusServiceWatcher(
                    QStringLiteral("org.kde.StatusNotifierWatcher"),
                    bus,
                    QDBusServiceWatcher::WatchForRegistration |
                        QDBusServiceWatcher::WatchForOwnerChange,
                    this);
                connect(
                    m_dbusTrayWatcher,
                    &QDBusServiceWatcher::serviceRegistered,
                    this,
                    &TrayManager::onStatusNotifierWatcherAppeared);
                connect(
                    m_dbusTrayWatcher,
                    &QDBusServiceWatcher::serviceOwnerChanged,
                    this,
                    [this](const QString &, const QString &, const QString &newOwner) {
                        if (!newOwner.isEmpty()) {
                            onStatusNotifierWatcherAppeared();
                        }
                    });
            }
            if (!m_dbusHostSignalConnected) {
                m_dbusHostSignalConnected = bus.connect(
                    QStringLiteral("org.kde.StatusNotifierWatcher"),
                    QStringLiteral("/StatusNotifierWatcher"),
                    QStringLiteral("org.kde.StatusNotifierWatcher"),
                    QStringLiteral("StatusNotifierHostRegistered"),
                    this,
                    SLOT(checkDeferredTrayAvailability()));
            }
            QTimer::singleShot(0, this, &TrayManager::checkDeferredTrayAvailability);
        }
    }
}

void TrayManager::stopSystemTrayWatchers() {
    if (m_trayWaitDeadlineTimer) {
        m_trayWaitDeadlineTimer->stop();
    }
    if (m_trayWaitPollTimer) {
        m_trayWaitPollTimer->stop();
    }
    if (m_watcherHostRetryTimer) {
        m_watcherHostRetryTimer->stop();
    }
    m_watcherHostRetriesRemaining = 0;

    if (m_dbusHostSignalConnected) {
        QDBusConnection bus = QDBusConnection::sessionBus();
        if (bus.isConnected()) {
            bus.disconnect(
                QStringLiteral("org.kde.StatusNotifierWatcher"),
                QStringLiteral("/StatusNotifierWatcher"),
                QStringLiteral("org.kde.StatusNotifierWatcher"),
                QStringLiteral("StatusNotifierHostRegistered"),
                this,
                SLOT(checkDeferredTrayAvailability()));
        }
        m_dbusHostSignalConnected = false;
    }
    if (m_dbusTrayWatcher) {
        m_dbusTrayWatcher->disconnect(this);
        m_dbusTrayWatcher->deleteLater();
        m_dbusTrayWatcher = nullptr;
    }
}

void TrayManager::onStatusNotifierWatcherAppeared() {
    if (m_tearingDown || m_trayAvailable) {
        return;
    }
    checkDeferredTrayAvailability();
    if (m_trayAvailable) {
        return;
    }
    // lxqt-panel registers org.kde.StatusNotifierWatcher before RegisterStatusNotifierHost
    // and does not emit StatusNotifierHostRegistered, so do a bounded follow-up burst.
    m_watcherHostRetriesRemaining = kWatcherHostRetryCount;
    if (!m_watcherHostRetryTimer) {
        m_watcherHostRetryTimer = new QTimer(this);
        m_watcherHostRetryTimer->setInterval(kWatcherHostRetryIntervalMs);
        connect(m_watcherHostRetryTimer, &QTimer::timeout, this, [this]() {
            if (m_tearingDown || m_trayAvailable) {
                if (m_watcherHostRetryTimer) {
                    m_watcherHostRetryTimer->stop();
                }
                return;
            }
            checkDeferredTrayAvailability();
            if (m_trayAvailable || --m_watcherHostRetriesRemaining <= 0) {
                if (m_watcherHostRetryTimer) {
                    m_watcherHostRetryTimer->stop();
                }
            }
        });
    }
    m_watcherHostRetryTimer->start();
}

void TrayManager::checkDeferredTrayAvailability() {
    if (m_tearingDown || m_trayAvailable) {
        return;
    }
    const SystemTrayProbeState probe = probeCurrentSystemTray();
    const bool xembedAllowed = !m_waitingForAutostartTray ||
                               !m_autostartTrayWaitElapsed.isValid() ||
                               m_autostartTrayWaitElapsed.elapsed() >= m_autostartXEmbedDeferMs;
    if (probe == SystemTrayProbeState::SniReady ||
        (probe == SystemTrayProbeState::XEmbedReady && xembedAllowed)) {
        adoptAvailableTray();
    }
}

void TrayManager::onAutostartTrayWaitTimedOut() {
    if (m_tearingDown || m_trayAvailable) {
        return;
    }
    m_waitingForAutostartTray = false;
    if (m_trayWaitDeadlineTimer) {
        m_trayWaitDeadlineTimer->stop();
    }
    if (m_trayWaitPollTimer) {
        m_trayWaitPollTimer->stop();
    }
    if (probeCurrentSystemTray() != SystemTrayProbeState::Unavailable) {
        adoptAvailableTray();
        return;
    }
    std::cerr << "[washi] system tray unavailable; using Notes List fallback\n";
    m_app.setQuitOnLastWindowClosed(true);
    showNotesList();
}

void TrayManager::adoptAvailableTray() {
    if (m_tearingDown || m_trayAvailable) {
        return;
    }
    m_waitingForAutostartTray = false;
    stopSystemTrayWatchers();
    m_trayAvailable = true;
    m_app.setQuitOnLastWindowClosed(false);
    setupTrayIcon(true);
    if (hideFromDockEnabled()) {
        applyHideFromDock(true);
    }
    std::cerr << "[washi] system tray became available; tray icon initialized\n";
}

void TrayManager::setupTrayIcon(bool syncSubmenu) {
    m_trayIcon = new QSystemTrayIcon(utils::createTrayIcon(), this);
    m_trayIcon->setToolTip(QStringLiteral("Washi"));
    connect(
        m_trayIcon,
        &QSystemTrayIcon::activated,
        this,
        [this](QSystemTrayIcon::ActivationReason) { dismissBusyCursor(); });

    m_menu = new widgets::WashiMenu();
    buildMenu(syncSubmenu);
    connect(m_menu, &QMenu::aboutToShow, this, &TrayManager::syncShowNoteSubmenu);
    connect(m_menu, &QMenu::triggered, this, [this](QAction *) { dismissBusyCursor(); });

    m_trayIcon->setContextMenu(m_menu);
    if (QSystemTrayIcon::isSystemTrayAvailable()) {
        m_trayIcon->show();
        sni::installSniActivationSuppressor();
    }
}

void TrayManager::buildMenu(bool syncSubmenu) {
    if (!m_menu) {
        return;
    }
    m_menu->clear();

    const QString iconColor = QLatin1String(theme::kMenuTextColor);
    constexpr int kIconPx = theme::kMenuIconPx;

    auto *newNoteAction = new QAction(
        utils::createTrayMenuIcon(
            QStringLiteral("plus"), QStringLiteral("list-add-symbolic"), iconColor, kIconPx),
        QStringLiteral("New Note"),
        m_menu);
    connect(newNoteAction, &QAction::triggered, this, [this]() { createNewNote(); });
    m_menu->addAction(newNoteAction);

    auto *notesListAction = new QAction(
        utils::createTrayMenuIcon(
            QStringLiteral("align-left"),
            QStringLiteral("format-justify-left-symbolic"),
            iconColor,
            kIconPx),
        QStringLiteral("Notes List"),
        m_menu);
    connect(notesListAction, &QAction::triggered, this, &TrayManager::showNotesList);
    m_menu->addAction(notesListAction);

    auto *showAllAction = new QAction(
        utils::createTrayMenuIcon(
            QStringLiteral("maximize"),
            QStringLiteral("view-fullscreen-symbolic"),
            iconColor,
            kIconPx),
        QStringLiteral("Show All Notes"),
        m_menu);
    connect(showAllAction, &QAction::triggered, this, &TrayManager::showAllNotes);
    m_menu->addAction(showAllAction);

    m_showNoteMenu = m_menu->addWashiMenu(
        utils::createTrayMenuIcon(
            QStringLiteral("note"),
            QStringLiteral("document-edit-symbolic"),
            iconColor,
            kIconPx),
        QStringLiteral("Show Note"));
    connect(m_showNoteMenu, &QMenu::aboutToShow, this, &TrayManager::syncShowNoteSubmenu);
    connect(m_showNoteMenu, &QMenu::triggered, this, [this](QAction *) { dismissBusyCursor(); });
    m_showNoteSnapshot.reset();
    if (syncSubmenu) {
        syncShowNoteSubmenu();
    }

    m_menu->addSeparator();

    auto *settingsAction = new QAction(
        utils::createTrayMenuIcon(
            QStringLiteral("settings"),
            QStringLiteral("preferences-system-symbolic"),
            iconColor,
            kIconPx),
        QStringLiteral("Settings"),
        m_menu);
    connect(settingsAction, &QAction::triggered, this, &TrayManager::showSettings);
    m_menu->addAction(settingsAction);

    auto *shortcutsAction = new QAction(
        utils::createTrayMenuIcon(
            QStringLiteral("keyboard"),
            QStringLiteral("input-keyboard-symbolic"),
            iconColor,
            kIconPx),
        QStringLiteral("Keyboard Shortcuts"),
        m_menu);
    connect(shortcutsAction, &QAction::triggered, this, &TrayManager::showShortcuts);
    m_menu->addAction(shortcutsAction);

    auto *aboutAction = new QAction(
        utils::createTrayMenuIcon(
            QStringLiteral("info-circle"),
            QStringLiteral("help-about-symbolic"),
            iconColor,
            kIconPx),
        QStringLiteral("About Washi"),
        m_menu);
    connect(aboutAction, &QAction::triggered, this, &TrayManager::showAbout);
    m_menu->addAction(aboutAction);

    m_menu->addSeparator();

    auto *quitAction = new QAction(
        utils::createTrayMenuIcon(
            QStringLiteral("x"),
            QStringLiteral("window-close-symbolic"),
            iconColor,
            kIconPx),
        QStringLiteral("Quit"),
        m_menu);
    connect(quitAction, &QAction::triggered, this, &TrayManager::quitApp);
    m_menu->addAction(quitAction);
}

void TrayManager::quitApp() {
    m_app.setProperty("is_quitting", true);
    saveAllNotes();
    m_skipNextAboutToQuitSave = true;
    if (m_menu) {
        m_menu->close();
    }
    if (m_trayIcon) {
        m_trayIcon->hide();
    }
    QApplication::processEvents();
    xwm::endStartupNotification();
    m_app.quit();
}

std::vector<TrayManager::SubmenuEntry> TrayManager::desiredShowNoteEntries() const {
    if (m_openNotes.isEmpty()) {
        return {{QStringLiteral("empty"), {}, QStringLiteral("(no saved notes)")}};
    }

    QList<StickyNote *> notes;
    notes.reserve(m_openNotes.size());
    for (const auto &ptr : m_openNotes) {
        if (StickyNote *n = ptr.data()) {
            notes.append(n);
        }
    }
    if (notes.isEmpty()) {
        return {{QStringLiteral("empty"), {}, QStringLiteral("(no saved notes)")}};
    }

    std::sort(notes.begin(), notes.end(), [](const StickyNote *a, const StickyNote *b) {
        return a->lastEdited() > b->lastEdited();
    });

    const int cap = std::max(0, config::kTrayMenuNoteLimit);
    const int shownCount = (cap > 0) ? std::min<int>(cap, static_cast<int>(notes.size()))
                                     : static_cast<int>(notes.size());

    std::vector<SubmenuEntry> entries;
    entries.reserve(static_cast<std::size_t>(shownCount + 1));
    for (int i = 0; i < shownCount; ++i) {
        StickyNote *note = notes.at(i);
        QString title =
            note->title().isEmpty() ? QString::fromLatin1(config::kDefaultNoteTitle) : note->title();
        if (title.size() > config::kMaxTitleLength) {
            title = title.left(config::kMaxTitleLength - 1) + QStringLiteral("\u2026");
        }
        entries.emplace_back(QStringLiteral("note"), note->noteId(), title);
    }

    const int hidden = static_cast<int>(notes.size()) - shownCount;
    if (hidden > 0) {
        entries.emplace_back(
            QStringLiteral("more"), QString(), QStringLiteral("+%1 more\u2026").arg(hidden));
    }
    return entries;
}

void TrayManager::syncShowNoteSubmenu() {
    if (!m_showNoteMenu) {
        return;
    }

    const std::vector<SubmenuEntry> desired = desiredShowNoteEntries();
    if (m_showNoteSnapshot.has_value() && *m_showNoteSnapshot == desired) {
        return;
    }

    if (m_showNoteSnapshot.has_value() && m_showNoteSnapshot->size() == desired.size()) {
        const QList<QAction *> actions = m_showNoteMenu->actions();
        if (static_cast<std::size_t>(actions.size()) == desired.size()) {
            bool sameKeys = true;
            for (std::size_t i = 0; i < desired.size(); ++i) {
                const auto &[okind, oid, olabel] = m_showNoteSnapshot->at(i);
                const auto &[nkind, nid, nlabel] = desired.at(i);
                Q_UNUSED(olabel);
                Q_UNUSED(nlabel);
                if (okind != nkind || oid != nid) {
                    sameKeys = false;
                    break;
                }
            }
            if (sameKeys) {
                for (int i = 0; i < actions.size(); ++i) {
                    const QString &label = std::get<2>(desired.at(static_cast<std::size_t>(i)));
                    if (actions.at(i)->text() != label) {
                        actions.at(i)->setText(label);
                    }
                }
                m_showNoteSnapshot = desired;
                return;
            }
        }
    }

    m_showNoteMenu->clear();
    const QIcon noteIcon = utils::createTrayMenuIcon(
        QStringLiteral("note"),
        QStringLiteral("document-edit-symbolic"),
        QLatin1String(theme::kMenuTextColor),
        theme::kMenuIconPx);

    for (const auto &[kind, noteId, label] : desired) {
        if (kind == QLatin1String("note")) {
            auto *action = new QAction(noteIcon, label, m_showNoteMenu);
            connect(action, &QAction::triggered, this, [this, noteId]() { focusNote(noteId); });
            m_showNoteMenu->addAction(action);
        } else {
            auto *hint = new QAction(label, m_showNoteMenu);
            hint->setEnabled(false);
            m_showNoteMenu->addAction(hint);
        }
    }

    m_showNoteSnapshot = desired;
}

void TrayManager::focusNote(const QString &noteId) {
    StickyNote *note = m_openNotes.value(noteId).data();
    if (!note) {
        const std::optional<storage::NoteRecord> data = storage::getDb()->getNote(noteId);
        if (data.has_value()) {
            CreateNoteOptions opts;
            opts.noteId = data->id;
            opts.content = data->content;
            opts.geometryData = data->geometry;
            opts.theme = data->theme;
            opts.collapsed = data->collapsed;
            opts.title = data->title;
            opts.lastEdited = data->lastEdited;
            opts.pinned = data->pinned;
            opts.decorated = data->decorated;
            opts.decoratorSize = data->decoratorSize;
            opts.decoratorOpacity = data->decoratorOpacity;
            opts.decoratorAnchor = data->decoratorAnchor;
            opts.decoratorFlipH = data->decoratorFlipH;
            opts.decoratorFlipV = data->decoratorFlipV;
            opts.expandedWidth = data->expandedWidth;
            opts.expandedHeight = data->expandedHeight;
            opts.keepOnDesktop = data->keepOnDesktop;
            opts.present = false;
            note = createNewNote(opts);
        }
    }
    if (!note) {
        return;
    }
    note->present(true, true);
    dismissBusyCursor();
}

void TrayManager::showNotesList() {
    if (!m_notesListWindow) {
        auto liveLookup = [this]() -> QHash<QString, NoteLiveSummary> {
            QHash<QString, NoteLiveSummary> map;
            map.reserve(m_openNotes.size());
            for (auto it = m_openNotes.constBegin(); it != m_openNotes.constEnd(); ++it) {
                StickyNote *note = it.value().data();
                if (!note) {
                    continue;
                }
                NoteLiveSummary s;
                s.title = note->title();
                s.theme = note->themeName();
                s.lastEdited = note->lastEdited();
                s.isOpenVisible = note->isNoteVisible();
                map.insert(it.key(), std::move(s));
            }
            return map;
        };
        m_notesListWindow = new NotesListWindow(std::move(liveLookup));
        m_notesListWindow->setAttribute(Qt::WA_DeleteOnClose, true);
        connect(m_notesListWindow, &NotesListWindow::newNoteRequested, this, [this]() {
            createNewNote();
            QTimer::singleShot(100, this, [this]() {
                if (m_notesListWindow) {
                    m_notesListWindow->refreshNotes();
                }
            });
        });
        connect(m_notesListWindow, &NotesListWindow::settingsRequested, this, &TrayManager::showSettings);
        connect(
            m_notesListWindow,
            &NotesListWindow::noteOpenRequested,
            this,
            [this](const QString &nid) {
                focusNote(nid);
                QTimer::singleShot(50, this, [this]() {
                    if (m_notesListWindow) {
                        m_notesListWindow->refreshNotes();
                    }
                });
            });
        connect(
            m_notesListWindow,
            &NotesListWindow::noteDeleteRequested,
            this,
            &TrayManager::handleNoteDeletion);
    }

    m_notesListWindow->present();
    dismissBusyCursor();
}

void TrayManager::handleInstanceAction(const QString &action) {
    if (action == QLatin1String("new-note") || action == QLatin1String("activate")) {
        createNewNote();
    } else if (action == QLatin1String("notes-list")) {
        showNotesList();
    }
}

void TrayManager::onNoteSaved(const QString &noteId) {
    if (m_notesListWindow && m_notesListWindow->isVisible()) {
        m_notesListWindow->refreshNote(noteId);
    }
    syncShowNoteSubmenu();
}

void TrayManager::onNoteOpened(const QString &noteId) {
    if (m_notesListWindow && m_notesListWindow->isVisible()) {
        m_notesListWindow->updateNoteOpenState(noteId, true);
    }
}

void TrayManager::onNoteClosed(const QString &noteId) {
    if (m_tearingDown) {
        return;
    }
    m_openNotes.remove(noteId);
    storage::getDb()->setNoteOpenStatus(noteId, false);
    if (m_notesListWindow && m_notesListWindow->isVisible()) {
        m_notesListWindow->updateNoteOpenState(noteId, false);
    }
    syncShowNoteSubmenu();
}

StickyNote *TrayManager::createNewNote(const CreateNoteOptions &opts) {
    StickyNoteInit init;
    init.noteId = opts.noteId;
    init.content = opts.content;
    init.geometryData = opts.geometryData;
    init.theme = opts.theme.isEmpty() ? QString::fromLatin1(config::kDefaultTheme) : opts.theme;
    init.collapsed = opts.collapsed;
    init.title = opts.title;
    init.lastEdited = opts.lastEdited;
    init.pinned = opts.pinned;
    init.hideFromDock = opts.hideFromDock.value_or(hideFromDockEnabled());
    init.decorated = opts.decorated;
    init.decoratorSize = opts.decoratorSize;
    init.decoratorOpacity = opts.decoratorOpacity;
    init.decoratorAnchor = opts.decoratorAnchor;
    init.decoratorFlipH = opts.decoratorFlipH;
    init.decoratorFlipV = opts.decoratorFlipV;
    init.expandedWidth = opts.expandedWidth;
    init.expandedHeight = opts.expandedHeight;
    init.keepOnDesktop = opts.keepOnDesktop;
    init.autoCollapseOnBlur = opts.autoCollapseOnBlur.value_or(autoCollapseEnabled());
    init.alreadyOpenInDb = opts.alreadyOpenInDb;
    init.noteFontSize = opts.noteFontSize;

    auto *note = new StickyNote(init);
    connect(note, &StickyNote::noteDeleted, this, &TrayManager::handleNoteDeletion);
    connect(note, &StickyNote::newNoteRequested, this, [this](const QString &themeName) {
        CreateNoteOptions next;
        next.theme = themeName;
        createNewNote(next);
    });
    connect(note, &StickyNote::notesListRequested, this, &TrayManager::showNotesList);
    connect(note, &StickyNote::noteSaved, this, &TrayManager::onNoteSaved);
    connect(note, &StickyNote::noteClosed, this, &TrayManager::onNoteClosed);
    connect(note, &StickyNote::noteOpened, this, &TrayManager::onNoteOpened);

    if (opts.present) {
        note->present(opts.focus, false);
    }

    m_openNotes.insert(note->noteId(), note);
    if (!opts.alreadyOpenInDb) {
        storage::getDb()->setNoteOpenStatus(note->noteId(), true);
        note->markOpenInDb(true);
    }
    if (!m_loadingNotes) {
        syncShowNoteSubmenu();
        dismissBusyCursor();
    }
    return note;
}

void TrayManager::showPreferences(const QString &page) {
    if (m_preferencesWindow && m_preferencesWindow->isVisible()) {
        m_preferencesWindow->showPage(page);
        m_preferencesWindow->raise();
        m_preferencesWindow->activateWindow();
        dismissBusyCursor();
        return;
    }
    auto *win = new PreferencesWindow(m_trayAvailable, m_xcbAvailable);
    win->setAttribute(Qt::WA_DeleteOnClose, true);
    connect(win, &PreferencesWindow::hideFromDockChanged, this, &TrayManager::applyHideFromDock);
    connect(
        win,
        &PreferencesWindow::autoCollapseChanged,
        this,
        &TrayManager::applyAutoCollapseOnBlur);
    connect(win, &PreferencesWindow::noteFontSizeChanged, this, &TrayManager::applyNoteFontSize);
    connect(win, &QDialog::finished, this, [this](int) { m_preferencesWindow.clear(); });
    m_preferencesWindow = win;
    win->showPage(page);
    win->show();
    dismissBusyCursor();
}

void TrayManager::showSettings() {
    showPreferences(QStringLiteral("settings"));
}

void TrayManager::showShortcuts() {
    showPreferences(QStringLiteral("shortcuts"));
}

void TrayManager::showAbout() {
    showPreferences(QStringLiteral("about"));
}

void TrayManager::showAllNotes() {
    if (m_openNotes.isEmpty()) {
        createNewNote();
        return;
    }
    for (const auto &ptr : m_openNotes) {
        if (StickyNote *note = ptr.data()) {
            note->present(false, false, true);
        }
    }
}

void TrayManager::handleNoteDeletion(const QString &noteId) {
    if (StickyNote *note = m_openNotes.take(noteId).data()) {
        note->disconnect(this);
        if (sender() != note) {
            note->discardAndClose();
        }
    }
    storage::getDb()->deleteNote(noteId);
    if (m_notesListWindow && m_notesListWindow->isVisible()) {
        m_notesListWindow->refreshNotes();
    }
    syncShowNoteSubmenu();
}

void TrayManager::loadNotes() {
    const auto db = storage::getDb();
    QList<storage::NoteRecord> notesData =
        db->getAllNotes(config::kStartupRestoreNoteLimit, true);

    const bool autoCollapse = autoCollapseEnabled();
    const bool hideFromDock = hideFromDockEnabled();
    const int noteFontSize = config::clampNoteFontSizeVariant(appSettings()->value(
        QString::fromLatin1(config::kSettingNoteFontSize), config::kFontSize));

    const bool isAutostart = (m_startupAction == QLatin1String("autostart"));
    const bool willOpenOther =
        (m_startupAction == QLatin1String("new-note") ||
         m_startupAction == QLatin1String("notes-list") || !m_trayAvailable);

    QSet<QString> unpinnedExpandedIds;
    for (const auto &rec : notesData) {
        if (!rec.collapsed && !rec.pinned && !rec.keepOnDesktop) {
            unpinnedExpandedIds.insert(rec.id);
        }
    }

    const bool forceCollapseUnpinned =
        autoCollapse &&
        (isAutostart || willOpenOther || unpinnedExpandedIds.size() > 1);
    QString singleFocusedId;
    if (autoCollapse && !forceCollapseUnpinned && unpinnedExpandedIds.size() == 1) {
        singleFocusedId = *unpinnedExpandedIds.constBegin();
    }

    if (!singleFocusedId.isEmpty()) {
        std::stable_partition(
            notesData.begin(),
            notesData.end(),
            [&singleFocusedId](const storage::NoteRecord &rec) {
                return rec.id != singleFocusedId;
            });
    }

    m_loadingNotes = true;
    struct CreatedPair {
        StickyNote *note;
        bool focus;
    };
    QList<CreatedPair> created;
    created.reserve(notesData.size());

    {
        xwm::ScopedPrepareBatch batch;
        for (const auto &rec : notesData) {
            bool collapsed = rec.collapsed;
            if (forceCollapseUnpinned && unpinnedExpandedIds.contains(rec.id)) {
                collapsed = true;
            }
            CreateNoteOptions opts;
            opts.noteId = rec.id;
            opts.content = rec.content;
            opts.geometryData = rec.geometry;
            opts.theme = rec.theme;
            opts.collapsed = collapsed;
            opts.title = rec.title;
            opts.lastEdited = rec.lastEdited;
            opts.pinned = rec.pinned;
            opts.decorated = rec.decorated;
            opts.decoratorSize = rec.decoratorSize;
            opts.decoratorOpacity = rec.decoratorOpacity;
            opts.decoratorAnchor = rec.decoratorAnchor;
            opts.decoratorFlipH = rec.decoratorFlipH;
            opts.decoratorFlipV = rec.decoratorFlipV;
            opts.expandedWidth = rec.expandedWidth;
            opts.expandedHeight = rec.expandedHeight;
            opts.keepOnDesktop = rec.keepOnDesktop;
            opts.present = false;
            opts.alreadyOpenInDb = true;
            opts.noteFontSize = noteFontSize;
            opts.hideFromDock = hideFromDock;
            opts.autoCollapseOnBlur = autoCollapse;

            StickyNote *note = createNewNote(opts);
            created.append(CreatedPair{note, rec.id == singleFocusedId});
        }
    }

    {
        xwm::ScopedQuietMapBatch quietBatch;
        for (const auto &pair : created) {
            if (pair.note) {
                pair.note->present(pair.focus, false);
            }
        }
    }

    m_loadingNotes = false;
    syncShowNoteSubmenu();
}

void TrayManager::handleCustomDecoratorDeleted(const QString &decoratorId) {
    if (decoratorId.isEmpty()) {
        return;
    }
    if (auto db = storage::getDb()) {
        db->clearDecorator(decoratorId);
    }
    const QList<QPointer<StickyNote>> notes = m_openNotes.values();
    for (const QPointer<StickyNote> &note : notes) {
        if (note && note->decoratorType() == decoratorId) {
            note->onDecoratorChanged(QStringLiteral("none"));
        }
    }
}

}  // namespace washi
