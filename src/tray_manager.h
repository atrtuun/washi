#pragma once

#include "config.h"
#include "single_instance.h"
#include "whats_new.h"

#include <QAction>
#include <QApplication>
#include <QByteArray>
#include <QElapsedTimer>
#include <QHash>
#include <QList>
#include <QMap>
#include <QObject>
#include <QPointer>
#include <QScreen>
#include <QSet>
#include <QSettings>
#include <QString>
#include <QSystemTrayIcon>
#include <QTimer>

#include <functional>
#include <optional>
#include <tuple>
#include <vector>

class QDBusServiceWatcher;

namespace washi {

class NotesListWindow;
class PreferencesWindow;
class StickyNote;

namespace widgets {
class WashiMenu;
}

enum class SystemTrayProbeState {
    Unavailable,
    SniReady,
    XEmbedReady,
};

struct TrayManagerOptions {
    QString startupAction = QString::fromLatin1(
        single_instance::kActivate.data(),
        static_cast<qsizetype>(single_instance::kActivate.size()));
    bool defaultAutostartEnabled = true;
    std::optional<bool> trayAvailableOverride;
    std::optional<bool> xcbAvailableOverride;
    std::optional<QMap<QString, whats_new::Release>> whatsNewReleasesOverride;
    std::function<SystemTrayProbeState()> trayProbeOverride;
    int autostartTrayWaitTimeoutMs = 10000;
    int autostartTrayPollIntervalMs = 500;
    int autostartXEmbedDeferMs = 2000;
};

struct CreateNoteOptions {
    QString noteId;
    QString content;
    QByteArray geometryData;
    QString theme;
    bool collapsed = false;
    std::optional<QString> title;
    std::optional<QString> lastEdited;
    bool pinned = false;
    QString decorated = QString::fromLatin1(config::kDefaultDecorator);
    double decoratorSize = config::kDefaultDecoratorSize;
    double decoratorOpacity = config::kDefaultDecoratorOpacity;
    QString decoratorAnchor = QString::fromLatin1(config::kDefaultDecoratorAnchor);
    bool decoratorFlipH = config::kDefaultDecoratorFlipH;
    bool decoratorFlipV = config::kDefaultDecoratorFlipV;
    int expandedWidth = 0;
    int expandedHeight = 0;
    bool keepOnDesktop = false;
    bool present = true;
    bool focus = false;
    bool alreadyOpenInDb = false;
    std::optional<int> noteFontSize;
    std::optional<bool> hideFromDock;
    std::optional<bool> autoCollapseOnBlur;
};

class TrayManager : public QObject {
    Q_OBJECT
public:
    explicit TrayManager(QApplication &app, const TrayManagerOptions &opts = {});
    ~TrayManager() override;

    bool isTrayAvailable() const noexcept { return m_trayAvailable; }
    bool isWaitingForAutostartTray() const noexcept { return m_waitingForAutostartTray; }
    bool isXcbAvailable() const noexcept { return m_xcbAvailable; }
    const QHash<QString, QPointer<StickyNote>> &openNotes() const noexcept { return m_openNotes; }
    QSystemTrayIcon *trayIcon() const noexcept { return m_trayIcon; }
    widgets::WashiMenu *trayMenu() const noexcept { return m_menu; }
    widgets::WashiMenu *showNoteMenu() const noexcept { return m_showNoteMenu; }
    NotesListWindow *notesListWindow() const noexcept;
    PreferencesWindow *preferencesWindow() const noexcept;

    StickyNote *createNewNote(const CreateNoteOptions &opts = {});
    void focusNote(const QString &noteId);

public slots:
    void handleInstanceAction(const QString &action);
    void showNotesList();
    void showPreferences(const QString &page = QStringLiteral("settings"));
    void showSettings();
    void showShortcuts();
    void showAbout();
    void showAllNotes();
    void saveAllNotes();
    void quitApp();
    void syncShowNoteSubmenu();
    void recheckSystemTrayAvailability();

private slots:
    void checkDeferredTrayAvailability();
    void onStatusNotifierWatcherAppeared();
    void onAutostartTrayWaitTimedOut();
    void onNoteSaved(const QString &noteId);
    void onNoteOpened(const QString &noteId);
    void onNoteClosed(const QString &noteId);
    void handleNoteDeletion(const QString &noteId);
    void applyHideFromDock(bool hidden);
    void applyAutoCollapseOnBlur(bool enabled);
    void applyNoteFontSize(int pointSize);
    void handleCustomDecoratorDeleted(const QString &decoratorId);
    void onDisplayScaleChanged();
    void scheduleDisplayScaleRefresh();
    void dismissBusyCursor();

private:
    using SubmenuEntry = std::tuple<QString, QString, QString>;  // kind, id, label

    bool hideFromDockEnabled() const;
    bool autoCollapseEnabled() const;
    QRect centeredRect(int width, int height) const;
    void createWelcomeNote();
    void showWhatsNew(QSettings &settings, bool skip);
    void connectScreen(QScreen *screen);
    void setupTrayIcon(bool syncSubmenu = true);
    void buildMenu(bool syncSubmenu = true);
    std::vector<SubmenuEntry> desiredShowNoteEntries() const;
    void loadNotes();
    SystemTrayProbeState probeCurrentSystemTray() const;
    void startSystemTrayWatchers();
    void stopSystemTrayWatchers();
    void adoptAvailableTray();

    QApplication &m_app;
    QString m_startupAction;
    bool m_defaultAutostartEnabled = true;
    bool m_trayAvailable = false;
    bool m_xcbAvailable = false;
    std::optional<QMap<QString, whats_new::Release>> m_whatsNewReleasesOverride;
    std::function<SystemTrayProbeState()> m_trayProbeOverride;
    int m_autostartTrayWaitTimeoutMs = 10000;
    int m_autostartTrayPollIntervalMs = 500;
    int m_autostartXEmbedDeferMs = 2000;
    bool m_waitingForAutostartTray = false;
    bool m_loadingNotes = false;
    bool m_tearingDown = false;
    bool m_skipNextAboutToQuitSave = false;

    QHash<QString, QPointer<StickyNote>> m_openNotes;
    QPointer<NotesListWindow> m_notesListWindow;
    QPointer<PreferencesWindow> m_preferencesWindow;

    QSystemTrayIcon *m_trayIcon = nullptr;
    widgets::WashiMenu *m_menu = nullptr;
    widgets::WashiMenu *m_showNoteMenu = nullptr;
    std::optional<std::vector<SubmenuEntry>> m_showNoteSnapshot;

    QTimer *m_screenRefreshTimer = nullptr;
    QSet<QScreen *> m_connectedScreens;
    QElapsedTimer m_autostartTrayWaitElapsed;
    QTimer *m_trayWaitDeadlineTimer = nullptr;
    QTimer *m_trayWaitPollTimer = nullptr;
    QTimer *m_watcherHostRetryTimer = nullptr;
    int m_watcherHostRetriesRemaining = 0;
    QDBusServiceWatcher *m_dbusTrayWatcher = nullptr;
    bool m_dbusHostSignalConnected = false;
};

}  // namespace washi
