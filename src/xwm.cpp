#include "xwm.h"

#include "xcb_client.h"

#include <QEvent>
#include <QGuiApplication>
#include <QHash>
#include <QObject>
#include <QPlatformSurfaceEvent>
#include <QPointer>
#include <QTimer>
#include <QVariant>
#include <QWindow>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <unordered_map>

namespace washi::xwm {

namespace {

inline constexpr const char *kStateAbove = "_NET_WM_STATE_ABOVE";
inline constexpr const char *kStateSkipTaskbar = "_NET_WM_STATE_SKIP_TASKBAR";
inline constexpr const char *kStateSkipPager = "_NET_WM_STATE_SKIP_PAGER";

inline constexpr uint32_t kMwmHintsFunctions = 1u << 0;
inline constexpr uint32_t kMwmHintsDecorations = 1u << 1;
inline constexpr uint32_t kMwmFuncResize = 1u << 1;
inline constexpr uint32_t kMwmFuncMove = 1u << 2;
inline constexpr uint32_t kMwmFuncMinimize = 1u << 3;
inline constexpr uint32_t kMwmFuncClose = 1u << 5;

const std::vector<uint32_t> &motifNoMaximizeValues() {
    static const std::vector<uint32_t> kValues = {
        kMwmHintsFunctions | kMwmHintsDecorations,
        kMwmFuncResize | kMwmFuncMove | kMwmFuncMinimize | kMwmFuncClose,
        0,
        0,
        0,
    };
    return kValues;
}

bool sendWmState(QWidget *widget, const std::vector<std::string> &atomNames, bool enabled) {
    if (!widget || !isXcbPlatform()) {
        return false;
    }
    const xcb_window_t winId = static_cast<xcb_window_t>(widget->winId());
    if (winId == 0) {
        return false;
    }
    std::vector<std::string> names = {"_NET_WM_STATE"};
    for (std::size_t i = 0; i < std::min<std::size_t>(2, atomNames.size()); ++i) {
        names.push_back(atomNames[i]);
    }
    return xcb::withConnection([&](xcb::XcbConnection &conn) {
        auto atomsMap = conn.internAtoms(names);
        const uint32_t a0 = atomNames.size() >= 1 ? atomsMap.at(atomNames[0]) : 0u;
        const uint32_t a1 = atomNames.size() >= 2 ? atomsMap.at(atomNames[1]) : 0u;
        const uint32_t payload[5] = {enabled ? 1u : 0u, a0, a1, 1u, 0u};
        conn.sendClientMessage(
            conn.root(),
            xcb::kEventMaskSubstructureRedirect | xcb::kEventMaskSubstructureNotify,
            winId,
            atomsMap.at("_NET_WM_STATE"),
            32,
            payload,
            sizeof(payload));
        conn.sync();
        return true;
    });
}

template <typename Fn>
bool withXcbWindow(QWidget *widget, Fn &&applyFn) {
    if (!widget || !isXcbPlatform()) {
        return false;
    }
    const xcb_window_t winId = static_cast<xcb_window_t>(widget->winId());
    if (winId == 0) {
        return false;
    }
    return xcb::withConnection([&](xcb::XcbConnection &conn) {
        const bool ok = applyFn(conn, winId);
        if (ok) {
            conn.sync();
        }
        return ok;
    });
}

xcb_window_t commitWindowPosition(QWidget *widget) {
    const xcb_window_t winId = static_cast<xcb_window_t>(widget->winId());
    if (QWindow *wh = widget->windowHandle()) {
        wh->setPosition(widget->geometry().topLeft());
    }
    return winId;
}

std::mutex g_circleRectCacheMutex;
std::unordered_map<uint64_t, std::vector<xcb_rectangle_t>> g_circleRectCache;
thread_local int t_prepareBatchDepth = 0;
thread_local bool t_prepareBatchDirty = false;
thread_local int t_quietMapBatchDepth = 0;

std::vector<uint32_t> bytesToU32(const std::vector<uint8_t> &bytes) {
    const std::size_t count = bytes.size() / sizeof(uint32_t);
    std::vector<uint32_t> words(count, 0u);
    if (count > 0) {
        std::memcpy(words.data(), bytes.data(), count * sizeof(uint32_t));
    }
    return words;
}

void setUserTimeOnConn(
    xcb::XcbConnection &conn,
    xcb_window_t winId,
    const std::unordered_map<std::string, xcb_atom_t> &atoms,
    uint32_t timestamp) {
    if (timestamp == 0) {
        return;
    }
    xcb_window_t targetWin = winId;
    const auto utwProp =
        conn.getProperty(winId, atoms.at("_NET_WM_USER_TIME_WINDOW"), xcb::kAtomWindow, 0, 1);
    if (utwProp.has_value() && utwProp->format == 32 && utwProp->data.size() >= sizeof(uint32_t)) {
        xcb_window_t utw = 0;
        std::memcpy(&utw, utwProp->data.data(), sizeof(utw));
        if (utw != 0) {
            targetWin = utw;
        }
    }
    conn.changeProperty(
        targetWin,
        atoms.at("_NET_WM_USER_TIME"),
        xcb::kAtomCardinal,
        32,
        &timestamp,
        sizeof(timestamp));
}

class QuietMapRestorer;

QHash<QWidget *, QPointer<QuietMapRestorer>> &pendingRestorers() {
    static QHash<QWidget *, QPointer<QuietMapRestorer>> map;
    return map;
}

void maybeFlushBatchAbove();
void flushSingleAboveImmediate(QuietMapRestorer *restorer);

class QuietMapRestorer : public QObject {
public:
    QuietMapRestorer(
        QWidget *widget,
        QWindow *window,
        xcb_window_t winId,
        bool restoreTakeFocus,
        bool removeBelowAfterMap,
        bool restoreAboveAfterMap,
        bool removeSkipTaskbarAfterMap)
        : QObject(widget),
          m_widgetKey(widget),
          m_widget(widget),
          m_window(window),
          m_winId(winId),
          m_restoreTakeFocus(restoreTakeFocus),
          m_removeBelowAfterMap(removeBelowAfterMap),
          m_restoreAboveAfterMap(restoreAboveAfterMap),
          m_removeSkipTaskbarAfterMap(removeSkipTaskbarAfterMap) {
        pendingRestorers().insert(m_widgetKey, this);
        if (m_window) {
            m_window->installEventFilter(this);
        }
        if (m_widget) {
            m_widget->installEventFilter(this);
        }
        m_fallbackTimer.setSingleShot(true);
        m_fallbackTimer.setInterval(1500);
        connect(&m_fallbackTimer, &QTimer::timeout, this, [this]() {
            finalize(m_widget && m_widget->isVisible());
        });
        if (t_quietMapBatchDepth == 0) {
            armFallbackTimer();
        }
    }

    ~QuietMapRestorer() override {
        m_fallbackTimer.stop();
        if (m_window) {
            m_window->removeEventFilter(this);
        }
        if (m_widget) {
            m_widget->removeEventFilter(this);
        }
        const bool wasRegistered = (pendingRestorers().value(m_widgetKey) == this);
        if (wasRegistered) {
            pendingRestorers().remove(m_widgetKey);
        }
        m_phaseADone = true;
        m_waitingForBatchAbove = false;
        if (wasRegistered && QGuiApplication::instance() != nullptr &&
            !QGuiApplication::closingDown()) {
            maybeFlushBatchAbove();
        }
    }

    bool isPhaseADone() const noexcept { return m_phaseADone; }
    bool isWaitingForBatchAbove() const noexcept { return m_waitingForBatchAbove; }
    QWidget *widget() const noexcept { return m_widget.data(); }
    xcb_window_t winId() const noexcept { return m_winId; }

    void armFallbackTimer() {
        if (m_phaseADone || m_fallbackArmed) {
            return;
        }
        m_fallbackArmed = true;
        QTimer::singleShot(0, this, [this]() {
            if (!m_phaseADone && !m_fallbackTimer.isActive()) {
                m_fallbackTimer.start();
            }
        });
    }

    void finishAndDelete() {
        m_phaseADone = true;
        m_waitingForBatchAbove = false;
        m_fallbackTimer.stop();
        if (m_window) {
            m_window->removeEventFilter(this);
        }
        if (m_widget) {
            m_widget->removeEventFilter(this);
        }
        if (pendingRestorers().value(m_widgetKey) == this) {
            pendingRestorers().remove(m_widgetKey);
        }
        deleteLater();
    }

    void cancelAndRestoreImmediate() {
        if (!m_phaseADone) {
            finalize(m_widget && m_widget->isVisible());
        }
        if (m_waitingForBatchAbove) {
            flushSingleAboveImmediate(this);
        }
    }

protected:
    bool eventFilter(QObject *obj, QEvent *event) override {
        if (obj == m_window && event->type() == QEvent::Expose) {
            if (!m_phaseADone && m_window && m_window->isExposed()) {
                finalize(true);
            }
        } else if (obj == m_window && event->type() == QEvent::PlatformSurface) {
            const auto *pse = static_cast<const QPlatformSurfaceEvent *>(event);
            if (pse->surfaceEventType() ==
                QPlatformSurfaceEvent::SurfaceAboutToBeDestroyed) {
                cancelWithoutRestore();
            }
        } else if (obj == m_widget && event->type() == QEvent::Hide) {
            if (!m_phaseADone) {
                finalize(false);
            } else if (m_waitingForBatchAbove) {
                finishAndDelete();
                maybeFlushBatchAbove();
            }
        }
        return false;
    }

private:
    void detachHooksOnly() {
        m_phaseADone = true;
        m_fallbackTimer.stop();
        if (m_window) {
            m_window->removeEventFilter(this);
        }
        if (m_widget) {
            m_widget->removeEventFilter(this);
        }
    }

    void cancelWithoutRestore() {
        if (m_phaseADone && !m_waitingForBatchAbove) {
            return;
        }
        finishAndDelete();
        maybeFlushBatchAbove();
    }

    void finalize(bool windowMapped) {
        if (m_phaseADone) {
            return;
        }
        QWidget *widget = m_widget.data();
        const xcb_window_t winId = m_winId;
        const bool restoreTakeFocus = m_restoreTakeFocus;
        const bool removeBelowAfterMap = m_removeBelowAfterMap;
        const bool restoreAboveAfterMap = m_restoreAboveAfterMap;
        const bool removeSkipTaskbarAfterMap = m_removeSkipTaskbarAfterMap;
        detachHooksOnly();

        if (!widget || !isXcbPlatform() || !widget->testAttribute(Qt::WA_WState_Created) ||
            static_cast<xcb_window_t>(widget->internalWinId()) != winId) {
            finishAndDelete();
            maybeFlushBatchAbove();
            return;
        }

        xcb::withConnection([&](xcb::XcbConnection &conn) {
            auto atoms = conn.internAtoms({
                "WM_PROTOCOLS",
                "WM_TAKE_FOCUS",
                "_NET_WM_STATE",
                "_NET_WM_STATE_ABOVE",
                "_NET_WM_STATE_BELOW",
                "_NET_WM_STATE_SKIP_TASKBAR",
                "_NET_WM_STATE_DEMANDS_ATTENTION",
                "_NET_WM_USER_TIME",
                "_NET_WM_USER_TIME_WINDOW",
            });

            const xcb_atom_t atomState = atoms.at("_NET_WM_STATE");
            const xcb_atom_t atomAbove = atoms.at("_NET_WM_STATE_ABOVE");
            const xcb_atom_t atomBelow = atoms.at("_NET_WM_STATE_BELOW");
            const xcb_atom_t atomSkipTaskbar = atoms.at("_NET_WM_STATE_SKIP_TASKBAR");
            const xcb_atom_t atomDemandsAttention =
                atoms.at("_NET_WM_STATE_DEMANDS_ATTENTION");

            if (windowMapped) {
                const uint32_t clearAttention[5] = {0u, atomDemandsAttention, 0u, 1u, 0u};
                conn.sendClientMessage(
                    conn.root(),
                    xcb::kEventMaskSubstructureRedirect | xcb::kEventMaskSubstructureNotify,
                    winId,
                    atomState,
                    32,
                    clearAttention,
                    sizeof(clearAttention));

                if (removeBelowAfterMap) {
                    const uint32_t ts = conn.currentServerTime();
                    setUserTimeOnConn(conn, winId, atoms, ts);
                    conn.lowerWindow(winId);
                    const uint32_t clearBelow[5] = {0u, atomBelow, 0u, 1u, 0u};
                    conn.sendClientMessage(
                        conn.root(),
                        xcb::kEventMaskSubstructureRedirect | xcb::kEventMaskSubstructureNotify,
                        winId,
                        atomState,
                        32,
                        clearBelow,
                        sizeof(clearBelow));
                }

                if (removeSkipTaskbarAfterMap) {
                    const uint32_t clearSkip[5] = {0u, atomSkipTaskbar, 0u, 1u, 0u};
                    conn.sendClientMessage(
                        conn.root(),
                        xcb::kEventMaskSubstructureRedirect | xcb::kEventMaskSubstructureNotify,
                        winId,
                        atomState,
                        32,
                        clearSkip,
                        sizeof(clearSkip));
                }
            } else {
                const auto stateProp =
                    conn.getProperty(winId, atomState, xcb::kAtomAtom, 0, 1024);
                std::vector<uint32_t> updated =
                    (stateProp.has_value() && stateProp->format == 32)
                        ? bytesToU32(stateProp->data)
                        : std::vector<uint32_t>{};
                if (removeBelowAfterMap) {
                    updated = removeAtom(updated, atomBelow);
                }
                if (removeSkipTaskbarAfterMap) {
                    updated = removeAtom(updated, atomSkipTaskbar);
                }
                if (restoreAboveAfterMap) {
                    updated = appendAtomUnique(std::move(updated), atomAbove);
                }
                if (updated.empty()) {
                    conn.deleteProperty(winId, atomState);
                } else {
                    conn.changeProperty(
                        winId,
                        atomState,
                        xcb::kAtomAtom,
                        32,
                        updated.data(),
                        updated.size() * sizeof(uint32_t));
                }
            }

            const auto hintsProp =
                conn.getProperty(winId, xcb::kAtomWmHints, xcb::kAtomWmHints, 0, 32);
            const std::vector<uint32_t> existingHints =
                (hintsProp.has_value() && hintsProp->format == 32)
                    ? bytesToU32(hintsProp->data)
                    : std::vector<uint32_t>{};
            const std::vector<uint32_t> focusableHints = makeFocusableWmHints(existingHints);
            conn.changeProperty(
                winId,
                xcb::kAtomWmHints,
                xcb::kAtomWmHints,
                32,
                focusableHints.data(),
                focusableHints.size() * sizeof(uint32_t));

            if (restoreTakeFocus) {
                const xcb_atom_t atomProtocols = atoms.at("WM_PROTOCOLS");
                const xcb_atom_t atomTakeFocus = atoms.at("WM_TAKE_FOCUS");
                const auto protoProp =
                    conn.getProperty(winId, atomProtocols, xcb::kAtomAtom, 0, 1024);
                const std::vector<uint32_t> existingProtos =
                    (protoProp.has_value() && protoProp->format == 32)
                        ? bytesToU32(protoProp->data)
                        : std::vector<uint32_t>{};
                const std::vector<uint32_t> restoredProtos =
                    appendAtomUnique(existingProtos, atomTakeFocus);
                conn.changeProperty(
                    winId,
                    atomProtocols,
                    xcb::kAtomAtom,
                    32,
                    restoredProtos.data(),
                    restoredProtos.size() * sizeof(uint32_t));
            }

            conn.sync();
            return true;
        });

        if (windowMapped && restoreAboveAfterMap && widget && widget->isVisible()) {
            m_waitingForBatchAbove = true;
        } else {
            finishAndDelete();
        }
        maybeFlushBatchAbove();
    }

    QWidget *m_widgetKey = nullptr;
    QPointer<QWidget> m_widget;
    QPointer<QWindow> m_window;
    xcb_window_t m_winId = 0;
    bool m_restoreTakeFocus = false;
    bool m_removeBelowAfterMap = false;
    bool m_restoreAboveAfterMap = false;
    bool m_removeSkipTaskbarAfterMap = false;
    bool m_phaseADone = false;
    bool m_waitingForBatchAbove = false;
    bool m_fallbackArmed = false;
    QTimer m_fallbackTimer;
};

void flushSingleAboveImmediate(QuietMapRestorer *restorer) {
    if (!restorer) {
        return;
    }
    QWidget *w = restorer->widget();
    const xcb_window_t winId = restorer->winId();
    if (w && isXcbPlatform() && w->testAttribute(Qt::WA_WState_Created) &&
        static_cast<xcb_window_t>(w->internalWinId()) == winId) {
        xcb::withConnection([&](xcb::XcbConnection &conn) {
            auto atoms = conn.internAtoms({"_NET_WM_STATE", "_NET_WM_STATE_ABOVE"});
            const xcb_atom_t atomState = atoms.at("_NET_WM_STATE");
            const xcb_atom_t atomAbove = atoms.at("_NET_WM_STATE_ABOVE");
            if (w->isVisible()) {
                const uint32_t payload[5] = {1u, atomAbove, 0u, 1u, 0u};
                conn.sendClientMessage(
                    conn.root(),
                    xcb::kEventMaskSubstructureRedirect | xcb::kEventMaskSubstructureNotify,
                    winId,
                    atomState,
                    32,
                    payload,
                    sizeof(payload));
            } else {
                const auto stateProp =
                    conn.getProperty(winId, atomState, xcb::kAtomAtom, 0, 1024);
                std::vector<uint32_t> states =
                    (stateProp.has_value() && stateProp->format == 32)
                        ? bytesToU32(stateProp->data)
                        : std::vector<uint32_t>{};
                states = appendAtomUnique(std::move(states), atomAbove);
                conn.changeProperty(
                    winId,
                    atomState,
                    xcb::kAtomAtom,
                    32,
                    states.data(),
                    states.size() * sizeof(uint32_t));
            }
            conn.sync();
            return true;
        });
    }
    restorer->finishAndDelete();
    maybeFlushBatchAbove();
}

void maybeFlushBatchAbove() {
    if (t_quietMapBatchDepth > 0) {
        return;
    }
    std::vector<QPointer<QuietMapRestorer>> waiting;
    const auto values = pendingRestorers().values();
    for (const auto &ptr : values) {
        QuietMapRestorer *r = ptr.data();
        if (!r) {
            continue;
        }
        if (!r->isPhaseADone()) {
            return;
        }
        if (r->isWaitingForBatchAbove()) {
            waiting.emplace_back(r);
        }
    }
    if (waiting.empty()) {
        return;
    }

    if (isXcbPlatform()) {
        xcb::withConnection([&](xcb::XcbConnection &conn) {
            auto atoms = conn.internAtoms({"_NET_WM_STATE", "_NET_WM_STATE_ABOVE"});
            const xcb_atom_t atomState = atoms.at("_NET_WM_STATE");
            const xcb_atom_t atomAbove = atoms.at("_NET_WM_STATE_ABOVE");
            for (const auto &ptr : waiting) {
                QuietMapRestorer *r = ptr.data();
                if (!r) {
                    continue;
                }
                QWidget *w = r->widget();
                const xcb_window_t winId = r->winId();
                if (w && w->isVisible() && w->testAttribute(Qt::WA_WState_Created) &&
                    static_cast<xcb_window_t>(w->internalWinId()) == winId) {
                    const uint32_t payload[5] = {1u, atomAbove, 0u, 1u, 0u};
                    conn.sendClientMessage(
                        conn.root(),
                        xcb::kEventMaskSubstructureRedirect | xcb::kEventMaskSubstructureNotify,
                        winId,
                        atomState,
                        32,
                        payload,
                        sizeof(payload));
                }
            }
            conn.sync();
            return true;
        });
    }

    for (const auto &ptr : waiting) {
        if (QuietMapRestorer *r = ptr.data()) {
            r->finishAndDelete();
        }
    }
}

}  // namespace

std::vector<uint32_t> makeNonFocusableWmHints(const std::vector<uint32_t> &existingWords) {
    std::vector<uint32_t> words = existingWords;
    if (words.size() < xcb::kWmHintsWordCount) {
        words.resize(xcb::kWmHintsWordCount, 0u);
    }
    words[0] |= xcb::kIcccmInputHint;
    words[1] = 0u;
    return words;
}

std::vector<uint32_t> makeFocusableWmHints(const std::vector<uint32_t> &existingWords) {
    std::vector<uint32_t> words = existingWords;
    if (words.size() < xcb::kWmHintsWordCount) {
        words.resize(xcb::kWmHintsWordCount, 0u);
    }
    words[0] |= xcb::kIcccmInputHint;
    words[1] = 1u;
    return words;
}

std::vector<uint32_t> removeAtom(const std::vector<uint32_t> &atoms, uint32_t atomToRemove) {
    std::vector<uint32_t> out;
    out.reserve(atoms.size());
    for (uint32_t atom : atoms) {
        if (atom != atomToRemove) {
            out.push_back(atom);
        }
    }
    return out;
}

std::vector<uint32_t> appendAtomUnique(std::vector<uint32_t> atoms, uint32_t atomToAdd) {
    if (std::find(atoms.begin(), atoms.end(), atomToAdd) == atoms.end()) {
        atoms.push_back(atomToAdd);
    }
    return atoms;
}

ScopedPrepareBatch::ScopedPrepareBatch() {
    ++t_prepareBatchDepth;
}

ScopedPrepareBatch::~ScopedPrepareBatch() {
    if (t_prepareBatchDepth > 0) {
        --t_prepareBatchDepth;
        if (t_prepareBatchDepth == 0 && t_prepareBatchDirty) {
            t_prepareBatchDirty = false;
            xcb::withConnection([](xcb::XcbConnection &conn) {
                conn.sync();
                return true;
            });
        }
    }
}

ScopedQuietMapBatch::ScopedQuietMapBatch() {
    ++t_quietMapBatchDepth;
}

ScopedQuietMapBatch::~ScopedQuietMapBatch() {
    if (t_quietMapBatchDepth > 0 && --t_quietMapBatchDepth == 0) {
        const auto values = pendingRestorers().values();
        for (const auto &ptr : values) {
            if (QuietMapRestorer *r = ptr.data(); r && !r->isPhaseADone()) {
                r->armFallbackTimer();
            }
        }
        maybeFlushBatchAbove();
    }
}

bool hasPendingQuietMap(const QWidget *widget) {
    return widget != nullptr &&
           pendingRestorers().value(const_cast<QWidget *>(widget)) != nullptr;
}

void closeCachedDisplay() {
    xcb::closeCachedConnection();
}

bool isXcbPlatform() {
    return QGuiApplication::platformName() == QLatin1String("xcb");
}

bool hasX11SystemTray() {
    if (!isXcbPlatform()) {
        return false;
    }
    return xcb::withConnection([](xcb::XcbConnection &conn) {
        const std::string selectionName =
            "_NET_SYSTEM_TRAY_S" + std::to_string(conn.screenNumber());
        const xcb_atom_t selectionAtom = conn.internAtom(selectionName);
        return selectionAtom != XCB_ATOM_NONE &&
               conn.getSelectionOwner(selectionAtom) != XCB_NONE;
    });
}

bool setAlwaysOnTop(QWidget *widget, bool enabled) {
    return sendWmState(widget, {kStateAbove}, enabled);
}

bool setSkipTaskbar(QWidget *widget, bool enabled) {
    return sendWmState(widget, {kStateSkipTaskbar, kStateSkipPager}, enabled);
}

bool setInitialWmStates(QWidget *widget, bool above, bool skipTaskbar) {
    if (!above && !skipTaskbar) {
        return true;
    }
    if (!widget || !isXcbPlatform()) {
        return false;
    }
    std::vector<std::string> stateNames;
    if (above) {
        stateNames.emplace_back(kStateAbove);
    }
    if (skipTaskbar) {
        stateNames.emplace_back(kStateSkipTaskbar);
        stateNames.emplace_back(kStateSkipPager);
    }
    const xcb_window_t winId = static_cast<xcb_window_t>(widget->winId());
    if (winId == 0) {
        return false;
    }
    return xcb::withConnection([&](xcb::XcbConnection &conn) {
        std::vector<std::string> names = {"_NET_WM_STATE"};
        names.insert(names.end(), stateNames.begin(), stateNames.end());
        auto atomsMap = conn.internAtoms(names);
        std::vector<uint32_t> ids;
        ids.reserve(stateNames.size());
        for (const auto &n : stateNames) {
            ids.push_back(atomsMap.at(n));
        }
        conn.changeProperty(
            winId,
            atomsMap.at("_NET_WM_STATE"),
            xcb::kAtomAtom,
            32,
            ids.data(),
            ids.size() * sizeof(uint32_t));
        conn.sync();
        return true;
    });
}

void prepareWindowForMap(QWidget *widget, const MapPrepareOptions &opts) {
    if (!widget) {
        return;
    }
    const xcb_window_t winId =
        opts.markPosition ? commitWindowPosition(widget)
                          : static_cast<xcb_window_t>(widget->winId());
    if (winId == 0 || !isXcbPlatform()) {
        return;
    }

    std::vector<std::string> stateAtoms;
    if (opts.above) {
        stateAtoms.emplace_back(kStateAbove);
    }
    if (opts.skipTaskbar) {
        stateAtoms.emplace_back(kStateSkipTaskbar);
        stateAtoms.emplace_back(kStateSkipPager);
    }

    const bool useResizeGravity = opts.resizeGravity.value_or(!opts.forgetGravity);
    const std::optional<uint32_t> bitGravity =
        opts.forgetGravity
            ? std::optional<uint32_t>(xcb::kGravityBitForget)
            : (useResizeGravity ? std::optional<uint32_t>(xcb::kGravityStatic)
                                : std::nullopt);

    const bool syncAfter = (t_prepareBatchDepth == 0);
    if (!syncAfter) {
        t_prepareBatchDirty = true;
    }

    xcb::withConnection([&](xcb::XcbConnection &conn) {
        conn.prepareWindowBatch(
            winId,
            opts.markPosition,
            stateAtoms,
            motifNoMaximizeValues(),
            true,
            bitGravity,
            syncAfter);
        widget->setProperty("_washi_prepared_win_id", static_cast<qulonglong>(winId));
        widget->setProperty("_washi_prepared_forget_gravity", opts.forgetGravity);
        widget->setProperty("_washi_prepared_resize_gravity", useResizeGravity);
        return true;
    });
}

void showWithoutActivating(QWidget *widget, bool placeBehind) {
    if (!widget || widget->isVisible()) {
        return;
    }

    if (!isXcbPlatform()) {
        const bool prevAttr = widget->testAttribute(Qt::WA_ShowWithoutActivating);
        QWindow *wh = widget->windowHandle();
        const QVariant prevProp =
            wh ? wh->property("_q_showWithoutActivating") : QVariant();

        widget->setAttribute(Qt::WA_ShowWithoutActivating, true);
        if (wh) {
            wh->setProperty("_q_showWithoutActivating", true);
        }

        struct RestoreGuard {
            QPointer<QWidget> w;
            bool prevAttr;
            QVariant prevProp;
            ~RestoreGuard() {
                if (!w) {
                    return;
                }
                w->setAttribute(Qt::WA_ShowWithoutActivating, prevAttr);
                if (QWindow *whAfter = w->windowHandle()) {
                    whAfter->setProperty("_q_showWithoutActivating", prevProp);
                }
            }
        } guard{widget, prevAttr, prevProp};

        widget->show();
        return;
    }

    if (QuietMapRestorer *existing = pendingRestorers().value(widget).data()) {
        existing->cancelAndRestoreImmediate();
    }

    const xcb_window_t winId = static_cast<xcb_window_t>(widget->winId());
    QWindow *wh = widget->windowHandle();
    if (winId == 0 || !wh) {
        widget->show();
        return;
    }

    QGuiApplication::sync();

    bool hadTakeFocus = false;
    bool addedBelow = false;
    bool restoreAbove = false;
    bool addedSkipTaskbar = false;
    const bool prepared = xcb::withConnection([&](xcb::XcbConnection &conn) {
        auto atoms = conn.internAtoms({
            "WM_PROTOCOLS",
            "WM_TAKE_FOCUS",
            "_NET_WM_STATE",
            "_NET_WM_STATE_ABOVE",
            "_NET_WM_STATE_BELOW",
            "_NET_WM_STATE_SKIP_TASKBAR",
            "_NET_WM_USER_TIME",
            "_NET_WM_USER_TIME_WINDOW",
        });

        const auto hintsProp =
            conn.getProperty(winId, xcb::kAtomWmHints, xcb::kAtomWmHints, 0, 32);
        const std::vector<uint32_t> existingHints =
            (hintsProp.has_value() && hintsProp->format == 32)
                ? bytesToU32(hintsProp->data)
                : std::vector<uint32_t>{};
        const std::vector<uint32_t> nonFocusableHints = makeNonFocusableWmHints(existingHints);
        conn.changeProperty(
            winId,
            xcb::kAtomWmHints,
            xcb::kAtomWmHints,
            32,
            nonFocusableHints.data(),
            nonFocusableHints.size() * sizeof(uint32_t));

        const xcb_atom_t atomProtocols = atoms.at("WM_PROTOCOLS");
        const xcb_atom_t atomTakeFocus = atoms.at("WM_TAKE_FOCUS");
        const auto protoProp =
            conn.getProperty(winId, atomProtocols, xcb::kAtomAtom, 0, 1024);
        if (protoProp.has_value() && protoProp->format == 32) {
            const std::vector<uint32_t> protos = bytesToU32(protoProp->data);
            if (std::find(protos.begin(), protos.end(), atomTakeFocus) != protos.end()) {
                hadTakeFocus = true;
                const std::vector<uint32_t> stripped = removeAtom(protos, atomTakeFocus);
                if (stripped.empty()) {
                    conn.deleteProperty(winId, atomProtocols);
                } else {
                    conn.changeProperty(
                        winId,
                        atomProtocols,
                        xcb::kAtomAtom,
                        32,
                        stripped.data(),
                        stripped.size() * sizeof(uint32_t));
                }
            }
        }

        const xcb_atom_t atomState = atoms.at("_NET_WM_STATE");
        const xcb_atom_t atomAbove = atoms.at("_NET_WM_STATE_ABOVE");
        const xcb_atom_t atomBelow = atoms.at("_NET_WM_STATE_BELOW");
        const xcb_atom_t atomSkipTaskbar = atoms.at("_NET_WM_STATE_SKIP_TASKBAR");
        const auto stateProp =
            conn.getProperty(winId, atomState, xcb::kAtomAtom, 0, 1024);
        std::vector<uint32_t> states =
            (stateProp.has_value() && stateProp->format == 32)
                ? bytesToU32(stateProp->data)
                : std::vector<uint32_t>{};

        const bool hadAbove =
            std::find(states.begin(), states.end(), atomAbove) != states.end();
        const bool hadSkipTaskbar =
            std::find(states.begin(), states.end(), atomSkipTaskbar) != states.end();
        bool stateModified = false;

        if (hadAbove) {
            states = removeAtom(states, atomAbove);
            restoreAbove = true;
            stateModified = true;
        } else if (placeBehind) {
            if (std::find(states.begin(), states.end(), atomBelow) == states.end()) {
                states.push_back(atomBelow);
                addedBelow = true;
                stateModified = true;
            }
        }

        if (!hadSkipTaskbar) {
            states.push_back(atomSkipTaskbar);
            addedSkipTaskbar = true;
            stateModified = true;
        }

        if (stateModified) {
            if (states.empty()) {
                conn.deleteProperty(winId, atomState);
            } else {
                conn.changeProperty(
                    winId,
                    atomState,
                    xcb::kAtomAtom,
                    32,
                    states.data(),
                    states.size() * sizeof(uint32_t));
            }
        }

        const uint32_t ts = conn.currentServerTime();
        setUserTimeOnConn(conn, winId, atoms, ts);
        conn.sync();
        return true;
    });

    if (prepared) {
        new QuietMapRestorer(
            widget, wh, winId, hadTakeFocus, addedBelow, restoreAbove, addedSkipTaskbar);
    }

    const bool prevAttr = widget->testAttribute(Qt::WA_ShowWithoutActivating);
    const QVariant prevProp = wh->property("_q_showWithoutActivating");
    widget->setAttribute(Qt::WA_ShowWithoutActivating, false);
    wh->setProperty("_q_showWithoutActivating", false);

    struct RestoreGuard {
        QPointer<QWidget> w;
        bool prevAttr;
        QVariant prevProp;
        ~RestoreGuard() {
            if (!w) {
                return;
            }
            w->setAttribute(Qt::WA_ShowWithoutActivating, prevAttr);
            if (QWindow *whAfter = w->windowHandle()) {
                whAfter->setProperty("_q_showWithoutActivating", prevProp);
            }
        }
    } guard{widget, prevAttr, prevProp};

    widget->show();
}

bool raiseWindow(QWidget *widget) {
    if (!widget) {
        return false;
    }
    if (!isXcbPlatform()) {
        widget->raise();
        return true;
    }
    const xcb_window_t winId = static_cast<xcb_window_t>(widget->winId());
    if (winId == 0) {
        return false;
    }
    return xcb::withConnection([&](xcb::XcbConnection &conn) {
        auto atoms = conn.internAtoms({"_NET_WM_USER_TIME", "_NET_WM_USER_TIME_WINDOW"});
        const uint32_t ts = conn.currentServerTime();
        setUserTimeOnConn(conn, winId, atoms, ts);
        conn.raiseWindow(winId);
        conn.sync();
        return true;
    });
}

bool disableMaximize(QWidget *widget) {
    return withXcbWindow(widget, [](xcb::XcbConnection &conn, xcb_window_t winId) {
        const xcb_atom_t atom = conn.internAtom("_MOTIF_WM_HINTS");
        const auto &vals = motifNoMaximizeValues();
        conn.changeProperty(winId, atom, atom, 32, vals.data(), vals.size() * sizeof(uint32_t));
        return true;
    });
}

bool setTransparentBackground(QWidget *widget) {
    return withXcbWindow(widget, [](xcb::XcbConnection &conn, xcb_window_t winId) {
        auto geom = conn.getGeometry(winId);
        if (!geom.has_value() || geom->depth != 32) {
            return false;
        }
        conn.changeWindowAttributes(winId, 0u, std::nullopt);
        return true;
    });
}

bool setForgetGravity(QWidget *widget) {
    return withXcbWindow(widget, [](xcb::XcbConnection &conn, xcb_window_t winId) {
        conn.changeWindowAttributes(winId, std::nullopt, xcb::kGravityBitForget);
        return true;
    });
}

bool setResizeGravity(QWidget *widget) {
    return withXcbWindow(widget, [](xcb::XcbConnection &conn, xcb_window_t winId) {
        conn.changeWindowAttributes(winId, std::nullopt, xcb::kGravityStatic);
        return true;
    });
}

bool setStaticGravity(QWidget *widget) {
    return setForgetGravity(widget);
}

std::vector<xcb_rectangle_t> circleScanlineRects(int offsetX, int offsetY, int diameter) {
    if (diameter <= 0) {
        return {};
    }
    const uint64_t key =
        (static_cast<uint64_t>(static_cast<uint16_t>(offsetX)) << 48) |
        (static_cast<uint64_t>(static_cast<uint16_t>(offsetY)) << 32) |
        static_cast<uint32_t>(diameter);
    {
        std::lock_guard<std::mutex> lock(g_circleRectCacheMutex);
        auto it = g_circleRectCache.find(key);
        if (it != g_circleRectCache.end()) {
            return it->second;
        }
    }

    const double radius = diameter / 2.0;
    std::vector<xcb_rectangle_t> rects;
    rects.reserve(static_cast<std::size_t>(diameter));
    for (int row = 0; row < diameter; ++row) {
        const double dy = (row + 0.5) - radius;
        const double spanSq = radius * radius - dy * dy;
        if (spanSq <= 0.0) {
            continue;
        }
        const double halfW = std::sqrt(spanSq);
        const int left = std::max(0, static_cast<int>(radius - halfW));
        const int right = std::min(diameter, static_cast<int>((radius + halfW) + 0.9999));
        const int width = right - left;
        if (width > 0) {
            rects.push_back(xcb_rectangle_t{
                static_cast<int16_t>(offsetX + left),
                static_cast<int16_t>(offsetY + row),
                static_cast<uint16_t>(width),
                1});
        }
    }

    std::lock_guard<std::mutex> lock(g_circleRectCacheMutex);
    if (g_circleRectCache.size() >= 16) {
        g_circleRectCache.clear();
    }
    g_circleRectCache.emplace(key, rects);
    return rects;
}

std::optional<QSize> nativeWindowSize(QWidget *widget) {
    if (!widget || !widget->testAttribute(Qt::WA_WState_Created) ||
        widget->windowHandle() == nullptr) {
        return std::nullopt;
    }
    std::optional<QSize> size;
    withXcbWindow(widget, [&](xcb::XcbConnection &conn, xcb_window_t winId) {
        auto geom = conn.getGeometry(winId);
        if (geom.has_value()) {
            size = QSize(geom->width, geom->height);
        }
        return false;
    });
    return size;
}

bool setCircleInputShape(QWidget *widget, int gutter, int diameter) {
    if (!widget || !isXcbPlatform()) {
        return false;
    }
    const xcb_window_t winId = static_cast<xcb_window_t>(widget->winId());
    if (winId == 0) {
        return false;
    }
    const double rawDpr = widget->devicePixelRatioF();
    const double dpr = std::max(1.0, rawDpr > 0.0 ? rawDpr : 1.0);

    return xcb::withConnection([&](xcb::XcbConnection &conn) {
        auto geom = conn.getGeometry(winId);
        if (!geom.has_value()) {
            return false;
        }
        const int geomWidth = geom->width;
        const int logicalW = std::max(1, widget->width());
        const double geomScale = static_cast<double>(geomWidth) / logicalW;
        const double scale = std::max(
            1.0, (geomWidth > 1 && std::abs(geomScale - dpr) <= 0.25) ? geomScale : dpr);
        const int off = static_cast<int>(std::llround(gutter * scale));
        const int diamPx = std::max(1, static_cast<int>(std::llround(diameter * scale)));

        const QVariantList shapeKey{
            static_cast<qulonglong>(winId), off, diamPx};
        if (widget->property("_washi_circle_input_shape").toList() == shapeKey) {
            return true;
        }
        const auto rects = circleScanlineRects(off, off, diamPx);
        if (rects.empty() || !conn.shapeRectanglesInput(winId, rects)) {
            return false;
        }
        conn.sync();
        widget->setProperty("_washi_circle_input_shape", shapeKey);
        return true;
    });
}

bool markPositionUserRequested(QWidget *widget) {
    if (!widget) {
        return false;
    }
    const xcb_window_t winId = commitWindowPosition(widget);
    if (winId == 0 || !isXcbPlatform()) {
        return false;
    }
    return xcb::withConnection([&](xcb::XcbConnection &conn) {
        auto prop = conn.getProperty(winId, xcb::kAtomWmNormalHints, 0, 0, 32);
        if (!prop.has_value() || prop->format != 32 || prop->data.size() < 4) {
            return false;
        }
        uint32_t flags = 0;
        std::memcpy(&flags, prop->data.data(), 4);
        flags |= xcb::kIcccmUsPosition | xcb::kIcccmUsSize;
        std::vector<uint8_t> updated = prop->data;
        std::memcpy(updated.data(), &flags, 4);
        conn.changeProperty(
            winId,
            xcb::kAtomWmNormalHints,
            xcb::kAtomWmSizeHints,
            32,
            updated.data(),
            updated.size());
        conn.sync();
        return true;
    });
}

bool endStartupNotification(const QString &startupId) {
    std::vector<QString> idsToClear;
    auto appendUnique = [&](const QString &val) {
        const QString trimmed = val.trimmed();
        if (!trimmed.isEmpty() &&
            std::find(idsToClear.begin(), idsToClear.end(), trimmed) == idsToClear.end()) {
            idsToClear.push_back(trimmed);
        }
    };

    if (!startupId.isEmpty()) {
        appendUnique(startupId);
    }

    for (const char *varName : {"XDG_ACTIVATION_TOKEN", "DESKTOP_STARTUP_ID"}) {
        if (const char *raw = std::getenv(varName)) {
            appendUnique(QString::fromUtf8(raw));
            ::unsetenv(varName);
        }
    }

    if (idsToClear.empty()) {
        return false;
    }

    return xcb::withConnection([&](xcb::XcbConnection &conn) {
        auto atoms = conn.internAtoms({"_NET_STARTUP_INFO", "_NET_STARTUP_INFO_BEGIN"});
        const xcb_atom_t atomStartup = atoms.at("_NET_STARTUP_INFO");
        const xcb_atom_t atomStartupBegin = atoms.at("_NET_STARTUP_INFO_BEGIN");
        bool sent = false;

        for (const QString &seqId : idsToClear) {
            QString safeId = seqId;
            safeId.replace(QLatin1Char('"'), QStringLiteral("\\\""));
            QByteArray msgPayload = QStringLiteral("remove: ID=\"%1\"").arg(safeId).toUtf8();
            msgPayload.append('\0');

            const xcb_window_t tempWin = conn.createTempWindow();
            const int total = msgPayload.size();
            for (int i = 0; i < total; i += 20) {
                const bool isLast = (i + 20 >= total);
                const xcb_atom_t atom = isLast ? atomStartup : atomStartupBegin;
                const std::size_t chunkLen = static_cast<std::size_t>(std::min(20, total - i));
                conn.sendClientMessage(
                    conn.root(),
                    xcb::kEventMaskPropertyChange,
                    tempWin,
                    atom,
                    8,
                    msgPayload.constData() + i,
                    chunkLen);
            }
            conn.destroyWindow(tempWin);
            sent = true;
        }
        conn.flush();
        return sent;
    });
}

}  // namespace washi::xwm
