#include "xcursor.h"

#include "xcb_client.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <fcntl.h>
#include <filesystem>
#include <iostream>
#include <poll.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <system_error>
#include <thread>
#include <unistd.h>
#include <unordered_map>
#include <vector>

namespace fs = std::filesystem;

namespace washi::xcursor {

namespace {

constexpr double kDefaultReadyTimeoutSec = 5.0;
constexpr double kSettleSec = 1.5;
constexpr double kPollSec = 0.1;
constexpr double kColdX11ConnectSec = 0.15;
constexpr double kWaylandSocketTimeoutSec = 0.5;
constexpr uint32_t kWaylandMaxMsgSize = 65536;
constexpr int kWaylandMaxMessages = 4096;

std::string envOrEmpty(const char *name) {
    const char *v = std::getenv(name);
    return v ? std::string(v) : std::string();
}

std::string trim(std::string_view sv) {
    std::size_t start = 0;
    while (start < sv.size() && std::isspace(static_cast<unsigned char>(sv[start]))) {
        ++start;
    }
    std::size_t end = sv.size();
    while (end > start && std::isspace(static_cast<unsigned char>(sv[end - 1]))) {
        --end;
    }
    return std::string(sv.substr(start, end - start));
}

std::string toUpper(std::string s) {
    for (char &ch : s) {
        ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    }
    return s;
}

std::string toLower(std::string s) {
    for (char &ch : s) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return s;
}

std::optional<int> parseDigits(std::string_view sv) {
    std::string t = trim(sv);
    if (t.empty()) {
        return std::nullopt;
    }
    for (char ch : t) {
        if (!std::isdigit(static_cast<unsigned char>(ch))) {
            return std::nullopt;
        }
    }
    try {
        return std::stoi(t);
    } catch (...) {
        return std::nullopt;
    }
}

bool matchResourceLine(
    std::string_view line, std::string_view key, std::string &outVal) {
    std::size_t pos = 0;
    while (pos < line.size() && std::isspace(static_cast<unsigned char>(line[pos]))) {
        ++pos;
    }
    if (!line.substr(pos).starts_with(key)) {
        return false;
    }
    pos += key.size();
    while (pos < line.size() && std::isspace(static_cast<unsigned char>(line[pos]))) {
        ++pos;
    }
    if (pos >= line.size() || line[pos] != ':') {
        return false;
    }
    ++pos;
    outVal = trim(line.substr(pos));
    return !outVal.empty();
}

struct CursorState {
    std::optional<int> size;
    std::optional<std::string> theme;
    std::optional<int> dpi;
};

std::optional<std::string> readResourceManager(double &outConnectElapsed) {
    const char *disp = std::getenv("DISPLAY");
    const std::optional<std::string> dispOpt =
        disp ? std::optional<std::string>(disp) : std::nullopt;
    try {
        if (!washi::xcb::hasCachedConnection(dispOpt)) {
            const auto started = std::chrono::steady_clock::now();
            washi::xcb::XcbConnection &conn = washi::xcb::getConnection(dispOpt);
            outConnectElapsed = std::max(
                0.0,
                std::chrono::duration<double>(
                    std::chrono::steady_clock::now() - started)
                    .count());
            auto prop = conn.getProperty(conn.root(), washi::xcb::kAtomResourceManager, 0);
            if (!prop.has_value()) {
                return std::nullopt;
            }
            return std::string(prop->data.begin(), prop->data.end());
        } else {
            washi::xcb::XcbConnection &conn = washi::xcb::getConnection(dispOpt);
            auto prop = conn.getProperty(conn.root(), washi::xcb::kAtomResourceManager, 0);
            if (!prop.has_value()) {
                return std::nullopt;
            }
            return std::string(prop->data.begin(), prop->data.end());
        }
    } catch (...) {
        washi::xcb::closeCachedConnection();
        return std::nullopt;
    }
}

CursorState readCursorState(double &outConnectElapsed) {
    const std::string text = readResourceManager(outConnectElapsed).value_or(std::string{});
    const CursorResources res = parseCursorResources(text);
    return CursorState{res.size, res.theme, parseXftDpi(text)};
}

bool isGnomeSession() {
    const std::string desktop = envOrEmpty("XDG_CURRENT_DESKTOP");
    std::size_t start = 0;
    while (start <= desktop.size()) {
        std::size_t colon = desktop.find(':', start);
        if (colon == std::string::npos) {
            colon = desktop.size();
        }
        const std::string part = toUpper(trim(std::string_view(desktop).substr(start, colon - start)));
        if (part == "GNOME" || part == "UNITY" || part == "UBUNTU") {
            return true;
        }
        start = colon + 1;
    }
    return false;
}

bool isWaylandSession() {
    const std::string sessionType = toLower(trim(envOrEmpty("XDG_SESSION_TYPE")));
    if (!sessionType.empty()) {
        return sessionType == "wayland";
    }
    return !envOrEmpty("WAYLAND_DISPLAY").empty();
}

bool writeAll(int fd, const void *buf, std::size_t len) {
    const auto *ptr = static_cast<const uint8_t *>(buf);
    std::size_t sent = 0;
    while (sent < len) {
        const ssize_t n = ::send(fd, ptr + sent, len - sent, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        if (n == 0) {
            return false;
        }
        sent += static_cast<std::size_t>(n);
    }
    return true;
}

void appendU32(std::vector<uint8_t> &buf, uint32_t v) {
    const uint8_t *p = reinterpret_cast<const uint8_t *>(&v);
    buf.insert(buf.end(), p, p + sizeof(uint32_t));
}

bool sendWaylandMsg(
    int fd, uint32_t objId, uint16_t opcode, const std::vector<uint8_t> &payload) {
    const uint32_t size = static_cast<uint32_t>(8 + payload.size());
    std::vector<uint8_t> msg;
    msg.reserve(size);
    appendU32(msg, objId);
    appendU32(msg, (size << 16) | static_cast<uint32_t>(opcode));
    msg.insert(msg.end(), payload.begin(), payload.end());
    return writeAll(fd, msg.data(), msg.size());
}

bool preferPortalSettings() {
    if (!envOrEmpty("FLATPAK_ID").empty()) {
        return true;
    }
    if (envOrEmpty("SNAP_NAME") != "washi") {
        return false;
    }
    const std::string snap = envOrEmpty("SNAP");
    return !snap.empty() && !fs::is_directory(fs::path(snap) / "gnome-platform");
}

// ---- Pre-Qt XDG Portal Settings reader via dlopen("libdbus-1.so.3") ----

struct DBusErrorC {
    const char *name;
    const char *message;
    unsigned int flags;
    void *padding[8];
};

struct DBusMessageIterC {
    void *privPtrs[4];
    int privInts[10];
    void *padding[8];
};

struct LibDbusApi {
    bool attempted = false;
    bool loaded = false;
    void *handle = nullptr;

    void (*error_init)(DBusErrorC *) = nullptr;
    void (*error_free)(DBusErrorC *) = nullptr;
    uint32_t (*error_is_set)(const DBusErrorC *) = nullptr;
    void *(*bus_get_private)(int, DBusErrorC *) = nullptr;
    void (*connection_set_exit_on_disconnect)(void *, uint32_t) = nullptr;
    void (*connection_close)(void *) = nullptr;
    void (*connection_unref)(void *) = nullptr;
    void *(*connection_send_with_reply_and_block)(void *, void *, int, DBusErrorC *) = nullptr;
    void *(*message_new_method_call)(const char *, const char *, const char *, const char *) = nullptr;
    void (*message_unref)(void *) = nullptr;
    void (*message_iter_init_append)(void *, DBusMessageIterC *) = nullptr;
    uint32_t (*message_iter_append_basic)(DBusMessageIterC *, int, const void *) = nullptr;
    uint32_t (*message_iter_init)(void *, DBusMessageIterC *) = nullptr;
    int (*message_iter_get_arg_type)(DBusMessageIterC *) = nullptr;
    void (*message_iter_recurse)(DBusMessageIterC *, DBusMessageIterC *) = nullptr;
    void (*message_iter_get_basic)(DBusMessageIterC *, void *) = nullptr;
};

LibDbusApi &loadLibDbus() {
    static LibDbusApi api;
    if (api.attempted) {
        return api;
    }
    api.attempted = true;
    api.handle = ::dlopen("libdbus-1.so.3", RTLD_LAZY | RTLD_LOCAL);
    if (!api.handle) {
        return api;
    }
    auto sym = [&](auto &fn, const char *name) {
        fn = reinterpret_cast<std::decay_t<decltype(fn)>>(::dlsym(api.handle, name));
        return fn != nullptr;
    };
    api.loaded =
        sym(api.error_init, "dbus_error_init") &&
        sym(api.error_free, "dbus_error_free") &&
        sym(api.error_is_set, "dbus_error_is_set") &&
        sym(api.bus_get_private, "dbus_bus_get_private") &&
        sym(api.connection_set_exit_on_disconnect, "dbus_connection_set_exit_on_disconnect") &&
        sym(api.connection_close, "dbus_connection_close") &&
        sym(api.connection_unref, "dbus_connection_unref") &&
        sym(api.connection_send_with_reply_and_block, "dbus_connection_send_with_reply_and_block") &&
        sym(api.message_new_method_call, "dbus_message_new_method_call") &&
        sym(api.message_unref, "dbus_message_unref") &&
        sym(api.message_iter_init_append, "dbus_message_iter_init_append") &&
        sym(api.message_iter_append_basic, "dbus_message_iter_append_basic") &&
        sym(api.message_iter_init, "dbus_message_iter_init") &&
        sym(api.message_iter_get_arg_type, "dbus_message_iter_get_arg_type") &&
        sym(api.message_iter_recurse, "dbus_message_iter_recurse") &&
        sym(api.message_iter_get_basic, "dbus_message_iter_get_basic");
    return api;
}

std::optional<std::string> portalSettingsGet(const char *key) {
    LibDbusApi &api = loadLibDbus();
    if (!api.loaded) {
        return std::nullopt;
    }

    DBusErrorC err {};
    api.error_init(&err);
    void *conn = api.bus_get_private(0 /* DBUS_BUS_SESSION */, &err);
    if (!conn || api.error_is_set(&err)) {
        api.error_free(&err);
        if (conn) {
            api.connection_close(conn);
            api.connection_unref(conn);
        }
        return std::nullopt;
    }
    api.error_free(&err);
    api.connection_set_exit_on_disconnect(conn, 0);

    std::optional<std::string> result;
    void *msg = api.message_new_method_call(
        "org.freedesktop.portal.Desktop",
        "/org/freedesktop/portal/desktop",
        "org.freedesktop.portal.Settings",
        "Read");
    void *reply = nullptr;
    if (msg) {
        DBusMessageIterC it {};
        api.message_iter_init_append(msg, &it);
        const char *ns = "org.gnome.desktop.interface";
        if (api.message_iter_append_basic(&it, 's', &ns) &&
            api.message_iter_append_basic(&it, 's', &key)) {
            api.error_init(&err);
            reply = api.connection_send_with_reply_and_block(conn, msg, 2000, &err);
            if (reply && !api.error_is_set(&err)) {
                DBusMessageIterC rit {};
                if (api.message_iter_init(reply, &rit)) {
                    DBusMessageIterC curr = rit;
                    for (int depth = 0; depth < 3; ++depth) {
                        if (api.message_iter_get_arg_type(&curr) == 'v') {
                            DBusMessageIterC next {};
                            api.message_iter_recurse(&curr, &next);
                            curr = next;
                        } else {
                            break;
                        }
                    }
                    const int argType = api.message_iter_get_arg_type(&curr);
                    if (argType == 'u') {
                        uint32_t v = 0;
                        api.message_iter_get_basic(&curr, &v);
                        result = std::to_string(v);
                    } else if (argType == 'i') {
                        int32_t v = 0;
                        api.message_iter_get_basic(&curr, &v);
                        result = std::to_string(v);
                    } else if (argType == 's') {
                        const char *v = nullptr;
                        api.message_iter_get_basic(&curr, &v);
                        if (v && *v) {
                            result = std::string(v);
                        }
                    }
                }
            }
            api.error_free(&err);
        }
    }

    if (reply) {
        api.message_unref(reply);
    }
    if (msg) {
        api.message_unref(msg);
    }
    api.connection_close(conn);
    api.connection_unref(conn);
    return result;
}

std::optional<std::string> findExecutableInPath(std::string_view name) {
    const std::string pathEnv = envOrEmpty("PATH");
    std::size_t start = 0;
    while (start <= pathEnv.size()) {
        std::size_t colon = pathEnv.find(':', start);
        if (colon == std::string::npos) {
            colon = pathEnv.size();
        }
        const std::string_view dir(pathEnv.data() + start, colon - start);
        if (!dir.empty()) {
            const fs::path cand = fs::path(dir) / name;
            if (::access(cand.c_str(), X_OK) == 0 && fs::is_regular_file(cand)) {
                return cand.string();
            }
        }
        start = colon + 1;
    }
    return std::nullopt;
}

std::optional<std::string> gsettingsExecutable() {
    if (auto found = findExecutableInPath("gsettings")) {
        return found;
    }
    const std::string snap = envOrEmpty("SNAP");
    if (!snap.empty()) {
        const fs::path cand = fs::path(snap) / "gnome-platform/usr/bin/gsettings";
        if (::access(cand.c_str(), X_OK) == 0) {
            return cand.string();
        }
    }
    return std::nullopt;
}

std::optional<std::string> gsettingsCliGet(const char *key) {
    const auto exe = gsettingsExecutable();
    if (!exe.has_value()) {
        return std::nullopt;
    }

    int pipeFds[2] {-1, -1};
    if (::pipe2(pipeFds, O_CLOEXEC) != 0) {
        return std::nullopt;
    }

    const pid_t pid = ::fork();
    if (pid < 0) {
        ::close(pipeFds[0]);
        ::close(pipeFds[1]);
        return std::nullopt;
    }
    if (pid == 0) {
        ::dup2(pipeFds[1], STDOUT_FILENO);
        ::close(pipeFds[0]);
        ::close(pipeFds[1]);
        const int devnull = ::open("/dev/null", O_WRONLY);
        if (devnull >= 0) {
            ::dup2(devnull, STDERR_FILENO);
            ::close(devnull);
        }
        const char *argv[] = {
            exe->c_str(), "get", "org.gnome.desktop.interface", key, nullptr};
        ::execv(exe->c_str(), const_cast<char *const *>(argv));
        ::_exit(127);
    }

    ::close(pipeFds[1]);
    std::string output;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (true) {
        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline) {
            ::kill(pid, SIGKILL);
            break;
        }
        const int timeoutMs = static_cast<int>(
            std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count());
        struct pollfd pfd {pipeFds[0], POLLIN, 0};
        const int rc = ::poll(&pfd, 1, std::max(1, timeoutMs));
        if (rc < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }
        if (rc == 0) {
            ::kill(pid, SIGKILL);
            break;
        }
        char buf[256];
        const ssize_t n = ::read(pipeFds[0], buf, sizeof(buf));
        if (n > 0) {
            output.append(buf, static_cast<std::size_t>(n));
        } else {
            break;
        }
    }
    ::close(pipeFds[0]);

    int status = 0;
    while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        return std::nullopt;
    }
    const std::string trimmed = trim(output);
    return trimmed.empty() ? std::nullopt : std::optional<std::string>(trimmed);
}

std::optional<std::string> gsettingsGet(const char *key) {
    if (preferPortalSettings()) {
        if (auto p = portalSettingsGet(key)) {
            return p;
        }
        return gsettingsCliGet(key);
    }
    if (auto g = gsettingsCliGet(key)) {
        return g;
    }
    return portalSettingsGet(key);
}

std::optional<int> gsettingsInt(const char *key) {
    const auto raw = gsettingsGet(key);
    if (!raw.has_value()) {
        return std::nullopt;
    }
    std::size_t pos = raw->find_last_of(" \t");
    const std::string last = (pos == std::string::npos) ? *raw : raw->substr(pos + 1);
    return parseDigits(last);
}

std::optional<std::string> gsettingsString(const char *key) {
    const auto raw = gsettingsGet(key);
    if (!raw.has_value()) {
        return std::nullopt;
    }
    std::string val = trim(*raw);
    if (val.size() >= 2 &&
        ((val.front() == '\'' && val.back() == '\'') ||
         (val.front() == '"' && val.back() == '"'))) {
        val = val.substr(1, val.size() - 2);
    }
    return val.empty() ? std::nullopt : std::optional<std::string>(val);
}

}  // namespace

CursorResources parseCursorResources(std::string_view text) {
    CursorResources res;
    std::string val;

    std::size_t start = 0;
    while (start <= text.size()) {
        std::size_t nl = text.find('\n', start);
        if (nl == std::string_view::npos) {
            nl = text.size();
        }
        const std::string_view line = text.substr(start, nl - start);
        if (!res.size.has_value() && matchResourceLine(line, "Xcursor.size", val)) {
            res.size = parseDigits(val);
        }
        if (!res.theme.has_value() && matchResourceLine(line, "Xcursor.theme", val)) {
            if (val.size() >= 2 && val.front() == '"' && val.back() == '"') {
                val = val.substr(1, val.size() - 2);
            }
            if (!val.empty() && val.find_first_of(" \t") == std::string::npos) {
                res.theme = val;
            }
        }
        start = nl + 1;
    }
    if (!res.size.has_value()) {
        res.theme.reset();
    }
    return res;
}

std::optional<int> parseXftDpi(std::string_view text) {
    std::string val;
    std::size_t start = 0;
    while (start <= text.size()) {
        std::size_t nl = text.find('\n', start);
        if (nl == std::string_view::npos) {
            nl = text.size();
        }
        const std::string_view line = text.substr(start, nl - start);
        if (matchResourceLine(line, "Xft.dpi", val)) {
            if (auto dpi = parseDigits(val)) {
                return dpi;
            }
        }
        start = nl + 1;
    }
    return std::nullopt;
}

std::optional<int> physicalCursorSize(
    std::optional<int> size,
    std::optional<int> dpi,
    std::optional<int> logicalSize) {
    if (!logicalSize.has_value() || !dpi.has_value() || *dpi == 0) {
        return size;
    }
    const double scale = static_cast<double>(*dpi) / 96.0;
    if (!size.has_value()) {
        return std::max(1, static_cast<int>(std::llround(*logicalSize * scale)));
    }
    if (scale >= 1.5 && *size == *logicalSize) {
        return std::max(1, static_cast<int>(std::llround(*logicalSize * scale)));
    }
    return size;
}

std::optional<std::string> waylandSocketPath() {
    const std::string disp = envOrEmpty("WAYLAND_DISPLAY");
    if (disp.empty()) {
        return std::nullopt;
    }
    if (disp.front() == '/') {
        return disp;
    }
    std::string runtimeDir = envOrEmpty("XDG_RUNTIME_DIR");
    if (runtimeDir.empty()) {
        return std::nullopt;
    }
    while (runtimeDir.size() > 1 && runtimeDir.back() == '/') {
        runtimeDir.pop_back();
    }

    const fs::path runtimePath(runtimeDir);
    const fs::path direct = runtimePath / disp;
    std::error_code ec;
    if (fs::exists(direct, ec)) {
        return direct.string();
    }

    // Without the gnome Snap extension, snapd points XDG_RUNTIME_DIR at
    // /run/user/<uid>/snap.<snap> while the host Wayland socket sits in the
    // parent /run/user/<uid>/ directory.
    if (!envOrEmpty("SNAP").empty()) {
        const fs::path parent = runtimePath.parent_path();
        if (!parent.empty() && parent != runtimePath) {
            const fs::path fallback = parent / disp;
            ec.clear();
            if (fs::exists(fallback, ec)) {
                return fallback.string();
            }
        }
    }
    return direct.string();
}

std::optional<int> waylandMaxOutputScale() {
    const auto sockPath = waylandSocketPath();
    if (!sockPath.has_value() || sockPath->size() >= sizeof(sockaddr_un::sun_path)) {
        return std::nullopt;
    }

    const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        return std::nullopt;
    }

    struct timeval tv {};
    tv.tv_sec = 0;
    tv.tv_usec = static_cast<suseconds_t>(kWaylandSocketTimeoutSec * 1'000'000.0);
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    struct sockaddr_un addr {};
    addr.sun_family = AF_UNIX;
    std::memcpy(addr.sun_path, sockPath->data(), sockPath->size() + 1);
    if (::connect(fd, reinterpret_cast<const struct sockaddr *>(&addr), sizeof(addr)) != 0) {
        ::close(fd);
        return std::nullopt;
    }

    std::vector<uint8_t> p1;
    appendU32(p1, 2);
    std::vector<uint8_t> p2;
    appendU32(p2, 3);
    if (!sendWaylandMsg(fd, 1, 1, p1) || !sendWaylandMsg(fd, 1, 0, p2)) {
        ::close(fd);
        return std::nullopt;
    }

    std::vector<uint8_t> buf;
    std::vector<std::pair<uint32_t, uint32_t>> outputs;
    uint32_t nextId = 4;
    std::unordered_map<uint32_t, int> scales;
    uint32_t doneId = 3;
    int phase = 1;

    auto readAtLeast = [&](std::size_t needed) -> bool {
        while (buf.size() < needed) {
            uint8_t chunk[4096];
            const ssize_t n = ::recv(fd, chunk, sizeof(chunk), 0);
            if (n < 0) {
                if (errno == EINTR) {
                    continue;
                }
                return false;
            }
            if (n == 0) {
                return false;
            }
            buf.insert(buf.end(), chunk, chunk + n);
        }
        return true;
    };

    std::optional<int> result;
    for (int msgIdx = 0; msgIdx < kWaylandMaxMessages; ++msgIdx) {
        if (!readAtLeast(8)) {
            break;
        }
        uint32_t objId = 0;
        uint32_t sizeOp = 0;
        std::memcpy(&objId, buf.data(), 4);
        std::memcpy(&sizeOp, buf.data() + 4, 4);
        const uint32_t size = sizeOp >> 16;
        const uint16_t opcode = static_cast<uint16_t>(sizeOp & 0xFFFFu);
        if (size < 8 || size > kWaylandMaxMsgSize) {
            break;
        }
        if (!readAtLeast(size)) {
            break;
        }

        const uint8_t *payload = buf.data() + 8;
        const std::size_t plen = size - 8;

        if (objId == 1 && opcode == 0) {
            break;
        }
        if (objId == 2 && opcode == 0) {
            if (plen < 8) {
                break;
            }
            uint32_t name = 0;
            uint32_t slen = 0;
            std::memcpy(&name, payload, 4);
            std::memcpy(&slen, payload + 4, 4);
            const std::size_t pad = (4 - (slen % 4)) % 4;
            if (slen == 0 || 8 + slen + pad + 4 > plen) {
                break;
            }
            const std::string iface(
                reinterpret_cast<const char *>(payload + 8), slen - 1);
            uint32_t ver = 0;
            std::memcpy(&ver, payload + 8 + slen + pad, 4);
            if (iface == "wl_output") {
                outputs.emplace_back(name, ver);
            }
        } else if (objId == doneId && opcode == 0) {
            if (phase == 1) {
                if (outputs.empty()) {
                    break;
                }
                static constexpr char kWlOutput[] = "wl_output";
                static constexpr uint32_t kIfaceLen = sizeof(kWlOutput);
                const std::size_t pad = (4 - (kIfaceLen % 4)) % 4;
                for (const auto &[name, ver] : outputs) {
                    const uint32_t oid = nextId++;
                    const uint32_t bindVer = std::min<uint32_t>(ver, 2);
                    std::vector<uint8_t> bp;
                    appendU32(bp, name);
                    appendU32(bp, kIfaceLen);
                    bp.insert(bp.end(), kWlOutput, kWlOutput + kIfaceLen);
                    bp.insert(bp.end(), pad, 0);
                    appendU32(bp, bindVer);
                    appendU32(bp, oid);
                    sendWaylandMsg(fd, 2, 0, bp);
                    scales[oid] = 1;
                }
                doneId = nextId++;
                std::vector<uint8_t> sp;
                appendU32(sp, doneId);
                sendWaylandMsg(fd, 1, 0, sp);
                phase = 2;
            } else {
                if (!scales.empty()) {
                    int maxScale = 1;
                    for (const auto &[_, s] : scales) {
                        maxScale = std::max(maxScale, s);
                    }
                    result = maxScale;
                }
                break;
            }
        } else if (auto it = scales.find(objId); it != scales.end() && opcode == 3) {
            if (plen >= 4) {
                int32_t factor = 0;
                std::memcpy(&factor, payload, 4);
                if (factor >= 1) {
                    it->second = factor;
                }
            }
        }

        buf.erase(buf.begin(), buf.begin() + size);
    }

    ::close(fd);
    return result;
}

std::optional<CursorResult> adoptSessionCursor(
    bool isAutostart,
    std::optional<double> timeoutSec) {
    if (const char *envSize = std::getenv("XCURSOR_SIZE"); envSize && *envSize) {
        return std::nullopt;
    }

    double connectElapsed = 0.0;
    CursorState state = readCursorState(connectElapsed);
    const std::optional<int> initialSize = state.size;
    const std::optional<int> initialDpi = state.dpi;
    double waited = 0.0;

    const bool isGnome = isGnomeSession();
    const bool isWayland = isWaylandSession();
    const std::optional<int> waylandScale =
        (isWayland && isGnome) ? waylandMaxOutputScale() : std::nullopt;

    std::optional<int> minScaledDpi;
    std::optional<int> fallbackDpi;
    if (waylandScale.has_value() && *waylandScale >= 2) {
        minScaledDpi = static_cast<int>(std::llround(96.0 * (*waylandScale - 0.5)));
        fallbackDpi = 96 * (*waylandScale);
    }

    auto isScaledReady = [&](const std::optional<int> &curSize,
                             const std::optional<int> &curDpi) -> bool {
        if (!curSize.has_value()) {
            return false;
        }
        if (minScaledDpi.has_value()) {
            return curDpi.has_value() && *curDpi >= *minScaledDpi;
        }
        if (waylandScale.has_value() && *waylandScale == 1) {
            return true;
        }
        return false;
    };

    const bool coldX11WithoutWaylandScale =
        !waylandScale.has_value() && connectElapsed >= kColdX11ConnectSec &&
        (!state.dpi.has_value() || *state.dpi < 144);

    const bool needsWait = isAutostart ||
        (isWayland && isGnome &&
         (!state.size.has_value() || coldX11WithoutWaylandScale ||
          (minScaledDpi.has_value() &&
           (!state.dpi.has_value() || *state.dpi < *minScaledDpi))));

    if (needsWait) {
        const double limit = timeoutSec.value_or(kDefaultReadyTimeoutSec);
        const auto started = std::chrono::steady_clock::now();
        auto lastTuple = std::make_tuple(state.size, state.theme, state.dpi);
        auto stableSince = started;

        while (true) {
            const auto now = std::chrono::steady_clock::now();
            const auto curTuple = std::make_tuple(state.size, state.theme, state.dpi);
            if (curTuple != lastTuple) {
                lastTuple = curTuple;
                stableSince = now;
            }
            if (isScaledReady(state.size, state.dpi)) {
                break;
            }
            const double stableSec =
                std::chrono::duration<double>(now - stableSince).count();
            const double elapsedSec =
                std::chrono::duration<double>(now - started).count();
            if (!minScaledDpi.has_value() && state.size.has_value() &&
                stableSec >= kSettleSec) {
                break;
            }
            if (elapsedSec >= limit) {
                break;
            }
            std::this_thread::sleep_for(std::chrono::duration<double>(kPollSec));
            double ignoredElapsed = 0.0;
            state = readCursorState(ignoredElapsed);
        }
        waited = std::chrono::duration<double>(
                     std::chrono::steady_clock::now() - started)
                     .count();
    }

    if (isGnome) {
        std::optional<int> effectiveDpi = state.dpi;
        if (fallbackDpi.has_value() && minScaledDpi.has_value() &&
            (!effectiveDpi.has_value() || *effectiveDpi < *minScaledDpi)) {
            effectiveDpi = fallbackDpi;
        }
        const bool alreadyScaled =
            !isAutostart && !needsWait && state.size.has_value() &&
            effectiveDpi.has_value() &&
            *state.size >= static_cast<int>(
                std::llround(24.0 * (static_cast<double>(*effectiveDpi) / 96.0)));
        const std::optional<int> logicalSize =
            (!alreadyScaled && effectiveDpi.has_value() && *effectiveDpi > 0 &&
             (!state.size.has_value() ||
              static_cast<double>(*effectiveDpi) / 96.0 >= 1.5))
                ? gsettingsInt("cursor-size")
                : std::nullopt;
        state.size = physicalCursorSize(state.size, effectiveDpi, logicalSize);
        if (state.size.has_value() && !state.theme.has_value()) {
            state.theme = gsettingsString("cursor-theme");
        }
    }

    const char *label = isAutostart ? "login cursor" : "session cursor";
    if (!state.size.has_value()) {
        if (isAutostart || needsWait) {
            std::cerr << "[washi] " << label
                      << ": session size/theme unavailable; using the toolkit defaults\n"
                      << std::flush;
        }
        return std::nullopt;
    }

    const std::string sizeStr = std::to_string(*state.size);
    ::setenv("XCURSOR_SIZE", sizeStr.c_str(), 0);
    if (state.theme.has_value() && !state.theme->empty()) {
        ::setenv("XCURSOR_THEME", state.theme->c_str(), 0);
    }

    if (isAutostart || needsWait || state.size != initialSize) {
        std::cerr << "[washi] " << label << ": size=" << *state.size << "px theme='"
                  << (state.theme.has_value() ? *state.theme : "default") << "' (initial ";
        if (initialSize.has_value()) {
            std::cerr << *initialSize << "px@"
                      << (initialDpi.has_value() ? std::to_string(*initialDpi) : "?")
                      << "dpi";
        } else {
            std::cerr << "unset";
        }
        std::cerr << ", settled " << waited << "s)\n" << std::flush;
    }
    return CursorResult{*state.size, state.theme};
}

}  // namespace washi::xcursor
