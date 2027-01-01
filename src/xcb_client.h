#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <xcb/shape.h>
#include <xcb/xcb.h>

namespace washi::xcb {

inline constexpr xcb_atom_t kAtomAtom = XCB_ATOM_ATOM;
inline constexpr xcb_atom_t kAtomCardinal = XCB_ATOM_CARDINAL;
inline constexpr xcb_atom_t kAtomResourceManager = XCB_ATOM_RESOURCE_MANAGER;
inline constexpr xcb_atom_t kAtomString = XCB_ATOM_STRING;
inline constexpr xcb_atom_t kAtomWindow = XCB_ATOM_WINDOW;
inline constexpr xcb_atom_t kAtomWmHints = XCB_ATOM_WM_HINTS;
inline constexpr xcb_atom_t kAtomWmNormalHints = XCB_ATOM_WM_NORMAL_HINTS;
inline constexpr xcb_atom_t kAtomWmSizeHints = XCB_ATOM_WM_SIZE_HINTS;

inline constexpr uint8_t kPropModeReplace = XCB_PROP_MODE_REPLACE;
inline constexpr uint32_t kCwBackPixel = XCB_CW_BACK_PIXEL;
inline constexpr uint32_t kCwBitGravity = XCB_CW_BIT_GRAVITY;
inline constexpr uint32_t kGravityBitForget = XCB_GRAVITY_BIT_FORGET;
inline constexpr uint32_t kGravityStatic = XCB_GRAVITY_STATIC;

inline constexpr uint32_t kEventMaskSubstructureNotify = XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY;
inline constexpr uint32_t kEventMaskSubstructureRedirect = XCB_EVENT_MASK_SUBSTRUCTURE_REDIRECT;
inline constexpr uint32_t kEventMaskPropertyChange = XCB_EVENT_MASK_PROPERTY_CHANGE;

inline constexpr uint8_t kShapeSoSet = XCB_SHAPE_SO_SET;
inline constexpr uint8_t kShapeSkInput = XCB_SHAPE_SK_INPUT;
inline constexpr uint8_t kClipOrderingYxSorted = XCB_CLIP_ORDERING_YX_SORTED;

inline constexpr uint32_t kIcccmUsPosition = 1u;
inline constexpr uint32_t kIcccmUsSize = 2u;
inline constexpr uint32_t kIcccmInputHint = 1u;
inline constexpr uint32_t kWmHintsWordCount = 9u;

struct PropertyData {
    uint8_t format = 0;
    xcb_atom_t type = 0;
    std::vector<uint8_t> data;
};

struct WindowGeometry {
    uint8_t depth = 0;
    int16_t x = 0;
    int16_t y = 0;
    uint16_t width = 0;
    uint16_t height = 0;
};

class XcbConnection {
public:
    explicit XcbConnection(const char *displayName = nullptr);
    ~XcbConnection();

    XcbConnection(const XcbConnection &) = delete;
    XcbConnection &operator=(const XcbConnection &) = delete;

    xcb_window_t root() const noexcept { return m_root; }
    int screenNumber() const noexcept { return m_screenNum; }
    uint8_t rootDepth() const noexcept { return m_rootDepth; }
    xcb_visualid_t rootVisual() const noexcept { return m_rootVisual; }

    bool hasError() const noexcept;
    std::unordered_map<std::string, xcb_atom_t> internAtoms(
        const std::vector<std::string> &names);
    xcb_atom_t internAtom(const std::string &name);

    std::optional<PropertyData> getProperty(
        xcb_window_t window,
        xcb_atom_t atom,
        xcb_atom_t propType = 0,
        uint32_t longOffset = 0,
        uint32_t longLength = 1048576);

    void changeProperty(
        xcb_window_t window,
        xcb_atom_t atom,
        xcb_atom_t propType,
        uint8_t fmt,
        const void *data,
        std::size_t byteLen);

    void deleteProperty(xcb_window_t window, xcb_atom_t atom);
    xcb_window_t getSelectionOwner(xcb_atom_t selection);
    void lowerWindow(xcb_window_t window);
    void raiseWindow(xcb_window_t window);
    uint32_t currentServerTime();

    std::optional<WindowGeometry> getGeometry(xcb_window_t window);

    void changeWindowAttributes(
        xcb_window_t window,
        std::optional<uint32_t> backgroundPixel = std::nullopt,
        std::optional<uint32_t> bitGravity = std::nullopt);

    void prepareWindowBatch(
        xcb_window_t winId,
        bool markPosition,
        const std::vector<std::string> &stateAtoms,
        const std::vector<uint32_t> &motifValues,
        bool transparentBg,
        std::optional<uint32_t> bitGravity,
        bool syncAfter = true);

    void sendClientMessage(
        xcb_window_t targetWindow,
        uint32_t eventMask,
        xcb_window_t msgWindow,
        xcb_atom_t msgTypeAtom,
        uint8_t fmt,
        const void *data,
        std::size_t byteLen);

    xcb_window_t createTempWindow();
    void destroyWindow(xcb_window_t winId);

    bool shapeRectanglesInput(
        xcb_window_t winId, const std::vector<xcb_rectangle_t> &rects);

    void flush();
    void sync();
    void close();

private:
    void ensureConnected() const;

    xcb_connection_t *m_conn = nullptr;
    xcb_window_t m_root = 0;
    int m_screenNum = 0;
    xcb_window_t m_timestampWin = 0;
    uint8_t m_rootDepth = 0;
    xcb_visualid_t m_rootVisual = 0;
    std::unordered_map<std::string, xcb_atom_t> m_atoms;
};

bool hasCachedConnection(const std::optional<std::string> &displayEnv = std::nullopt);
XcbConnection &getConnection(const std::optional<std::string> &displayEnv = std::nullopt);
void closeCachedConnection();
bool withConnection(const std::function<bool(XcbConnection &)> &callback);

}  // namespace washi::xcb
