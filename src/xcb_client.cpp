#include "xcb_client.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <unordered_set>

namespace washi::xcb {

namespace {

std::mutex g_connMutex;
std::unique_ptr<XcbConnection> g_cachedConn;
bool g_hasDisplayEnv = false;
std::string g_cachedDisplayEnv;
bool g_atexitRegistered = false;

std::string currentDisplayEnv(bool &hasEnv) {
    const char *env = std::getenv("DISPLAY");
    if (env == nullptr) {
        hasEnv = false;
        return {};
    }
    hasEnv = true;
    return std::string(env);
}

void ensureAtexit() {
    if (!g_atexitRegistered) {
        g_atexitRegistered = true;
        std::atexit(closeCachedConnection);
    }
}

}  // namespace

XcbConnection::XcbConnection(const char *displayName) {
    int screenNum = 0;
    m_conn = ::xcb_connect(displayName, &screenNum);
    if (!m_conn) {
        throw std::runtime_error("xcb_connect failed");
    }
    if (::xcb_connection_has_error(m_conn)) {
        ::xcb_disconnect(m_conn);
        m_conn = nullptr;
        throw std::runtime_error("xcb connection error");
    }

    const xcb_setup_t *setup = ::xcb_get_setup(m_conn);
    xcb_screen_iterator_t it = ::xcb_setup_roots_iterator(setup);
    const int target = std::max(0, screenNum);
    int actualScreen = 0;
    for (int i = 0; i < target && it.rem > 1; ++i) {
        ::xcb_screen_next(&it);
        ++actualScreen;
    }
    if (!it.data) {
        close();
        throw std::runtime_error("no X11 screens available");
    }
    m_root = it.data->root;
    m_screenNum = actualScreen;
    m_rootDepth = it.data->root_depth;
    m_rootVisual = it.data->root_visual;
}

XcbConnection::~XcbConnection() {
    close();
}

bool XcbConnection::hasError() const noexcept {
    return !m_conn || ::xcb_connection_has_error(m_conn) != 0;
}

void XcbConnection::ensureConnected() const {
    if (hasError()) {
        throw std::runtime_error("XCB connection closed");
    }
}

std::unordered_map<std::string, xcb_atom_t> XcbConnection::internAtoms(
    const std::vector<std::string> &names) {
    ensureConnected();
    std::unordered_map<std::string, xcb_atom_t> result;
    std::vector<std::pair<std::string, xcb_intern_atom_cookie_t>> pending;
    std::unordered_set<std::string> queued;

    for (const std::string &name : names) {
        auto it = m_atoms.find(name);
        if (it != m_atoms.end()) {
            result[name] = it->second;
        } else if (queued.insert(name).second) {
            pending.emplace_back(
                name,
                ::xcb_intern_atom(
                    m_conn, 0, static_cast<uint16_t>(name.size()), name.data()));
        }
    }

    for (const auto &[name, cookie] : pending) {
        xcb_intern_atom_reply_t *rep = ::xcb_intern_atom_reply(m_conn, cookie, nullptr);
        if (!rep) {
            throw std::runtime_error("xcb_intern_atom failed for " + name);
        }
        const xcb_atom_t atom = rep->atom;
        std::free(rep);
        m_atoms[name] = atom;
        result[name] = atom;
    }

    ensureConnected();
    return result;
}

xcb_atom_t XcbConnection::internAtom(const std::string &name) {
    auto it = m_atoms.find(name);
    if (it != m_atoms.end()) {
        return it->second;
    }
    return internAtoms({name}).at(name);
}

std::optional<PropertyData> XcbConnection::getProperty(
    xcb_window_t window,
    xcb_atom_t atom,
    xcb_atom_t propType,
    uint32_t longOffset,
    uint32_t longLength) {
    ensureConnected();
    const xcb_get_property_cookie_t cookie =
        ::xcb_get_property(m_conn, 0, window, atom, propType, longOffset, longLength);
    xcb_get_property_reply_t *rep = ::xcb_get_property_reply(m_conn, cookie, nullptr);
    if (!rep) {
        ensureConnected();
        return std::nullopt;
    }
    std::optional<PropertyData> out;
    if (rep->type != 0 && rep->format != 0) {
        PropertyData prop;
        prop.format = rep->format;
        prop.type = rep->type;
        const int nbytes = ::xcb_get_property_value_length(rep);
        if (nbytes > 0) {
            const auto *bytes =
                static_cast<const uint8_t *>(::xcb_get_property_value(rep));
            prop.data.assign(bytes, bytes + nbytes);
        }
        out = std::move(prop);
    }
    std::free(rep);
    ensureConnected();
    return out;
}

void XcbConnection::changeProperty(
    xcb_window_t window,
    xcb_atom_t atom,
    xcb_atom_t propType,
    uint8_t fmt,
    const void *data,
    std::size_t byteLen) {
    ensureConnected();
    const uint32_t elemLen = fmt >= 8 ? static_cast<uint32_t>(byteLen / (fmt / 8)) : 0;
    ::xcb_change_property(
        m_conn, kPropModeReplace, window, atom, propType, fmt, elemLen, data);
}

void XcbConnection::deleteProperty(xcb_window_t window, xcb_atom_t atom) {
    ensureConnected();
    ::xcb_delete_property(m_conn, window, atom);
}

xcb_window_t XcbConnection::getSelectionOwner(xcb_atom_t selection) {
    ensureConnected();
    if (selection == XCB_ATOM_NONE) {
        return XCB_NONE;
    }
    const xcb_get_selection_owner_cookie_t cookie = ::xcb_get_selection_owner(m_conn, selection);
    xcb_get_selection_owner_reply_t *rep = ::xcb_get_selection_owner_reply(m_conn, cookie, nullptr);
    if (!rep) {
        ensureConnected();
        return XCB_NONE;
    }
    const xcb_window_t owner = rep->owner;
    std::free(rep);
    ensureConnected();
    return owner;
}

void XcbConnection::lowerWindow(xcb_window_t window) {
    ensureConnected();
    const uint32_t mode = XCB_STACK_MODE_BELOW;
    ::xcb_configure_window(m_conn, window, XCB_CONFIG_WINDOW_STACK_MODE, &mode);
}

void XcbConnection::raiseWindow(xcb_window_t window) {
    ensureConnected();
    const uint32_t mode = XCB_STACK_MODE_ABOVE;
    ::xcb_configure_window(m_conn, window, XCB_CONFIG_WINDOW_STACK_MODE, &mode);
}

uint32_t XcbConnection::currentServerTime() {
    ensureConnected();
    const xcb_atom_t propAtom = internAtom("_WASHI_TIMESTAMP");
    if (m_timestampWin == 0) {
        m_timestampWin = ::xcb_generate_id(m_conn);
        const uint32_t mask = XCB_CW_EVENT_MASK;
        const uint32_t vals[1] = {XCB_EVENT_MASK_PROPERTY_CHANGE};
        ::xcb_create_window(
            m_conn,
            m_rootDepth,
            m_timestampWin,
            m_root,
            -100,
            -100,
            1,
            1,
            0,
            XCB_WINDOW_CLASS_INPUT_OUTPUT,
            m_rootVisual,
            mask,
            vals);
    }
    ::xcb_change_property(
        m_conn, XCB_PROP_MODE_APPEND, m_timestampWin, propAtom, kAtomString, 8, 0, nullptr);
    sync();

    uint32_t ts = 0;
    while (xcb_generic_event_t *ev = ::xcb_poll_for_event(m_conn)) {
        if ((ev->response_type & ~0x80u) == XCB_PROPERTY_NOTIFY) {
            const auto *pev = reinterpret_cast<const xcb_property_notify_event_t *>(ev);
            if (pev->window == m_timestampWin) {
                ts = pev->time;
            }
        }
        std::free(ev);
    }
    return ts;
}

std::optional<WindowGeometry> XcbConnection::getGeometry(xcb_window_t window) {
    ensureConnected();
    const xcb_get_geometry_cookie_t cookie = ::xcb_get_geometry(m_conn, window);
    xcb_get_geometry_reply_t *rep = ::xcb_get_geometry_reply(m_conn, cookie, nullptr);
    if (!rep) {
        ensureConnected();
        return std::nullopt;
    }
    WindowGeometry geom{rep->depth, rep->x, rep->y, rep->width, rep->height};
    std::free(rep);
    ensureConnected();
    return geom;
}

void XcbConnection::changeWindowAttributes(
    xcb_window_t window,
    std::optional<uint32_t> backgroundPixel,
    std::optional<uint32_t> bitGravity) {
    ensureConnected();
    uint32_t mask = 0;
    uint32_t vals[2] {};
    std::size_t count = 0;
    // Ascending bit order required by XCB: CW_BACK_PIXEL (2) then CW_BIT_GRAVITY (16)
    if (backgroundPixel.has_value()) {
        mask |= kCwBackPixel;
        vals[count++] = *backgroundPixel;
    }
    if (bitGravity.has_value()) {
        mask |= kCwBitGravity;
        vals[count++] = *bitGravity;
    }
    if (mask == 0) {
        return;
    }
    ::xcb_change_window_attributes(m_conn, window, mask, vals);
}

void XcbConnection::prepareWindowBatch(
    xcb_window_t winId,
    bool markPosition,
    const std::vector<std::string> &stateAtoms,
    const std::vector<uint32_t> &motifValues,
    bool transparentBg,
    std::optional<uint32_t> bitGravity,
    bool syncAfter) {
    ensureConnected();

    std::vector<std::string> atomNames = {"_MOTIF_WM_HINTS"};
    if (!stateAtoms.empty()) {
        atomNames.emplace_back("_NET_WM_STATE");
        atomNames.insert(atomNames.end(), stateAtoms.begin(), stateAtoms.end());
    }

    // Phase 1: pipeline all InternAtom, GetProperty, and GetGeometry reads
    std::vector<std::pair<std::string, xcb_intern_atom_cookie_t>> atomCookies;
    std::unordered_set<std::string> seenNames;
    for (const std::string &name : atomNames) {
        if (!m_atoms.contains(name) && seenNames.insert(name).second) {
            atomCookies.emplace_back(
                name,
                ::xcb_intern_atom(
                    m_conn, 0, static_cast<uint16_t>(name.size()), name.data()));
        }
    }

    std::optional<xcb_get_property_cookie_t> hintsCookie;
    if (markPosition) {
        hintsCookie = ::xcb_get_property(
            m_conn, 0, winId, kAtomWmNormalHints, 0, 0, 32);
    }

    std::optional<xcb_get_geometry_cookie_t> geomCookie;
    if (transparentBg) {
        geomCookie = ::xcb_get_geometry(m_conn, winId);
    }

    // Drain every issued cookie
    for (const auto &[name, cookie] : atomCookies) {
        xcb_intern_atom_reply_t *rep = ::xcb_intern_atom_reply(m_conn, cookie, nullptr);
        if (rep) {
            m_atoms[name] = rep->atom;
            std::free(rep);
        }
    }

    std::optional<PropertyData> hintsProp;
    if (hintsCookie.has_value()) {
        xcb_get_property_reply_t *rep =
            ::xcb_get_property_reply(m_conn, *hintsCookie, nullptr);
        if (rep) {
            if (rep->type != 0 && rep->format != 0) {
                PropertyData pd;
                pd.format = rep->format;
                pd.type = rep->type;
                const int nbytes = ::xcb_get_property_value_length(rep);
                if (nbytes > 0) {
                    const auto *bytes =
                        static_cast<const uint8_t *>(::xcb_get_property_value(rep));
                    pd.data.assign(bytes, bytes + nbytes);
                }
                hintsProp = std::move(pd);
            }
            std::free(rep);
        }
    }

    std::optional<WindowGeometry> geom;
    if (geomCookie.has_value()) {
        xcb_get_geometry_reply_t *rep =
            ::xcb_get_geometry_reply(m_conn, *geomCookie, nullptr);
        if (rep) {
            geom = WindowGeometry{
                rep->depth, rep->x, rep->y, rep->width, rep->height};
            std::free(rep);
        }
    }

    // Phase 2: pipeline all writes, then sync once
    if (markPosition && hintsProp.has_value() && hintsProp->format == 32 &&
        hintsProp->data.size() >= 4) {
        uint32_t flags = 0;
        std::memcpy(&flags, hintsProp->data.data(), 4);
        flags |= kIcccmUsPosition | kIcccmUsSize;
        std::vector<uint8_t> updated = hintsProp->data;
        std::memcpy(updated.data(), &flags, 4);
        changeProperty(
            winId, kAtomWmNormalHints, kAtomWmSizeHints, 32, updated.data(), updated.size());
    }

    if (!stateAtoms.empty()) {
        auto stateAtomIt = m_atoms.find("_NET_WM_STATE");
        if (stateAtomIt != m_atoms.end()) {
            std::vector<uint32_t> stateIds;
            stateIds.reserve(stateAtoms.size());
            bool allFound = true;
            for (const std::string &name : stateAtoms) {
                auto it = m_atoms.find(name);
                if (it == m_atoms.end()) {
                    allFound = false;
                    break;
                }
                stateIds.push_back(it->second);
            }
            if (allFound) {
                changeProperty(
                    winId,
                    stateAtomIt->second,
                    kAtomAtom,
                    32,
                    stateIds.data(),
                    stateIds.size() * sizeof(uint32_t));
            }
        }
    }

    if (!motifValues.empty()) {
        auto motifIt = m_atoms.find("_MOTIF_WM_HINTS");
        if (motifIt != m_atoms.end()) {
            changeProperty(
                winId,
                motifIt->second,
                motifIt->second,
                32,
                motifValues.data(),
                motifValues.size() * sizeof(uint32_t));
        }
    }

    const std::optional<uint32_t> bgPixel =
        (transparentBg && geom.has_value() && geom->depth == 32)
            ? std::optional<uint32_t>(0u)
            : std::nullopt;
    if (bgPixel.has_value() || bitGravity.has_value()) {
        changeWindowAttributes(winId, bgPixel, bitGravity);
    }

    if (syncAfter) {
        sync();
    } else {
        flush();
    }
}

void XcbConnection::sendClientMessage(
    xcb_window_t targetWindow,
    uint32_t eventMask,
    xcb_window_t msgWindow,
    xcb_atom_t msgTypeAtom,
    uint8_t fmt,
    const void *data,
    std::size_t byteLen) {
    ensureConnected();
    xcb_client_message_event_t ev {};
    ev.response_type = XCB_CLIENT_MESSAGE;
    ev.format = fmt;
    ev.window = msgWindow;
    ev.type = msgTypeAtom;
    if (data && byteLen > 0) {
        std::memcpy(ev.data.data8, data, std::min<std::size_t>(20, byteLen));
    }
    ::xcb_send_event(
        m_conn,
        0,
        targetWindow,
        eventMask,
        reinterpret_cast<const char *>(&ev));
}

xcb_window_t XcbConnection::createTempWindow() {
    ensureConnected();
    const xcb_window_t wid = ::xcb_generate_id(m_conn);
    ::xcb_create_window(
        m_conn,
        m_rootDepth,
        wid,
        m_root,
        -100,
        -100,
        1,
        1,
        0,
        XCB_WINDOW_CLASS_INPUT_OUTPUT,
        m_rootVisual,
        0,
        nullptr);
    return wid;
}

void XcbConnection::destroyWindow(xcb_window_t winId) {
    if (!m_conn) {
        return;
    }
    ::xcb_destroy_window(m_conn, winId);
}

bool XcbConnection::shapeRectanglesInput(
    xcb_window_t winId, const std::vector<xcb_rectangle_t> &rects) {
    ensureConnected();
    if (rects.empty()) {
        return false;
    }
    ::xcb_shape_rectangles(
        m_conn,
        kShapeSoSet,
        kShapeSkInput,
        kClipOrderingYxSorted,
        winId,
        0,
        0,
        static_cast<uint32_t>(rects.size()),
        rects.data());
    return true;
}

void XcbConnection::flush() {
    ensureConnected();
    ::xcb_flush(m_conn);
}

void XcbConnection::sync() {
    ensureConnected();
    const xcb_get_input_focus_cookie_t cookie = ::xcb_get_input_focus(m_conn);
    xcb_get_input_focus_reply_t *rep = ::xcb_get_input_focus_reply(m_conn, cookie, nullptr);
    if (rep) {
        std::free(rep);
    }
    ensureConnected();
}

void XcbConnection::close() {
    xcb_connection_t *conn = m_conn;
    const xcb_window_t tsWin = m_timestampWin;
    m_conn = nullptr;
    m_timestampWin = 0;
    m_atoms.clear();
    if (conn) {
        if (tsWin != 0 && ::xcb_connection_has_error(conn) == 0) {
            ::xcb_destroy_window(conn, tsWin);
        }
        ::xcb_disconnect(conn);
    }
}

bool hasCachedConnection(const std::optional<std::string> &displayEnv) {
    std::lock_guard<std::mutex> lock(g_connMutex);
    bool hasEnv = false;
    std::string disp;
    if (displayEnv.has_value()) {
        hasEnv = true;
        disp = *displayEnv;
    } else {
        disp = currentDisplayEnv(hasEnv);
    }
    return g_cachedConn && g_hasDisplayEnv == hasEnv &&
           g_cachedDisplayEnv == disp && !g_cachedConn->hasError();
}

XcbConnection &getConnection(const std::optional<std::string> &displayEnv) {
    std::lock_guard<std::mutex> lock(g_connMutex);
    ensureAtexit();
    bool hasEnv = false;
    std::string disp;
    if (displayEnv.has_value()) {
        hasEnv = true;
        disp = *displayEnv;
    } else {
        disp = currentDisplayEnv(hasEnv);
    }
    if (g_cachedConn && g_hasDisplayEnv == hasEnv &&
        g_cachedDisplayEnv == disp && !g_cachedConn->hasError()) {
        return *g_cachedConn;
    }
    g_cachedConn.reset();
    auto conn = std::make_unique<XcbConnection>(hasEnv ? disp.c_str() : nullptr);
    g_cachedConn = std::move(conn);
    g_hasDisplayEnv = hasEnv;
    g_cachedDisplayEnv = std::move(disp);
    return *g_cachedConn;
}

void closeCachedConnection() {
    std::lock_guard<std::mutex> lock(g_connMutex);
    g_cachedConn.reset();
    g_hasDisplayEnv = false;
    g_cachedDisplayEnv.clear();
}

bool withConnection(const std::function<bool(XcbConnection &)> &callback) {
    try {
        XcbConnection &conn = getConnection();
        return callback(conn);
    } catch (const std::exception &) {
        closeCachedConnection();
        try {
            XcbConnection &conn = getConnection();
            return callback(conn);
        } catch (const std::exception &) {
            return false;
        }
    }
}

}  // namespace washi::xcb
