#pragma once

#include <QSize>
#include <QString>
#include <QWidget>

#include <cstdint>
#include <optional>
#include <vector>
#include <xcb/xcb.h>

namespace washi::xwm {

struct MapPrepareOptions {
    bool above = false;
    bool skipTaskbar = false;
    bool markPosition = true;
    bool forgetGravity = false;
    std::optional<bool> resizeGravity = std::nullopt;
};

void closeCachedDisplay();
bool isXcbPlatform();
bool hasX11SystemTray();

bool setAlwaysOnTop(QWidget *widget, bool enabled);
bool setSkipTaskbar(QWidget *widget, bool enabled);
bool setInitialWmStates(QWidget *widget, bool above = false, bool skipTaskbar = false);

void prepareWindowForMap(QWidget *widget, const MapPrepareOptions &opts);
inline void prepareWindowForMap(QWidget *widget) {
    prepareWindowForMap(widget, MapPrepareOptions{});
}

class ScopedPrepareBatch {
public:
    ScopedPrepareBatch();
    ~ScopedPrepareBatch();
    ScopedPrepareBatch(const ScopedPrepareBatch &) = delete;
    ScopedPrepareBatch &operator=(const ScopedPrepareBatch &) = delete;
};

class ScopedQuietMapBatch {
public:
    ScopedQuietMapBatch();
    ~ScopedQuietMapBatch();
    ScopedQuietMapBatch(const ScopedQuietMapBatch &) = delete;
    ScopedQuietMapBatch &operator=(const ScopedQuietMapBatch &) = delete;
};

bool hasPendingQuietMap(const QWidget *widget);
void showWithoutActivating(QWidget *widget, bool placeBehind = false);
bool raiseWindow(QWidget *widget);

std::vector<uint32_t> makeNonFocusableWmHints(const std::vector<uint32_t> &existingWords);
std::vector<uint32_t> makeFocusableWmHints(const std::vector<uint32_t> &existingWords);
std::vector<uint32_t> removeAtom(const std::vector<uint32_t> &atoms, uint32_t atomToRemove);
std::vector<uint32_t> appendAtomUnique(std::vector<uint32_t> atoms, uint32_t atomToAdd);

bool disableMaximize(QWidget *widget);
bool setTransparentBackground(QWidget *widget);
bool setForgetGravity(QWidget *widget);
bool setResizeGravity(QWidget *widget);
bool setStaticGravity(QWidget *widget);

std::vector<xcb_rectangle_t> circleScanlineRects(int offsetX, int offsetY, int diameter);
std::optional<QSize> nativeWindowSize(QWidget *widget);
bool setCircleInputShape(QWidget *widget, int gutter, int diameter);
bool markPositionUserRequested(QWidget *widget);
bool endStartupNotification(const QString &startupId = {});

}  // namespace washi::xwm
