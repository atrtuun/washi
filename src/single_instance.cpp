#include "single_instance.h"

#include <array>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <string>
#include <system_error>
#include <thread>
#include <utility>

#include <fcntl.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

namespace fs = std::filesystem;

namespace washi::single_instance {

namespace {

constexpr double kConnectTimeoutSec = 0.25;
constexpr std::size_t kMaxSocketPathBytes = 100;
constexpr int kListenBacklog = 128;
constexpr double kHandoffDeadlineSec = 2.0;
constexpr auto kHandoffRetryDelay = std::chrono::milliseconds(50);

bool isLockBusyErrno(int err) {
    return err == EACCES || err == EAGAIN;
}

bool isNoListenerErrno(int err) {
    return err == ENOENT || err == ECONNREFUSED || err == ENOTSOCK ||
           err == ENOTDIR || err == EISDIR;
}

std::string envOrEmpty(const char *name) {
    const char *val = std::getenv(name);
    return val ? std::string(val) : std::string();
}

fs::path fallbackRuntimeDir() {
    std::string tmpDir = envOrEmpty("TMPDIR");
    if (tmpDir.empty()) {
        tmpDir = "/tmp";
    }
    const uid_t uid = ::getuid();
    const fs::path fallback = fs::path(tmpDir) / ("washi-" + std::to_string(uid));

    if (::mkdir(fallback.c_str(), 0700) != 0 && errno != EEXIST) {
        throw std::system_error(errno, std::generic_category(), "mkdir fallback runtime dir");
    }

    struct stat info {};
    if (::lstat(fallback.c_str(), &info) != 0) {
        throw std::system_error(errno, std::generic_category(), "lstat fallback runtime dir");
    }
    if (!S_ISDIR(info.st_mode) || info.st_uid != uid) {
        throw std::system_error(EPERM, std::generic_category(), "unsafe fallback runtime directory");
    }
    if ((info.st_mode & 0077) != 0) {
        if (::chmod(fallback.c_str(), 0700) != 0) {
            throw std::system_error(errno, std::generic_category(), "chmod fallback runtime directory");
        }
        if (::lstat(fallback.c_str(), &info) != 0) {
            throw std::system_error(errno, std::generic_category(), "lstat fallback runtime directory");
        }
        if ((info.st_mode & 0077) != 0) {
            throw std::system_error(
                EACCES, std::generic_category(), "fallback runtime directory is not private");
        }
    }
    return fallback;
}

fs::path runtimeDir() {
    const std::string configured = envOrEmpty("XDG_RUNTIME_DIR");
    fs::path root = configured.empty() ? fallbackRuntimeDir() : fs::path(configured);
    std::error_code ec;
    fs::create_directories(root, ec);
    if (!ec) {
        ::chmod(root.c_str(), 0700);
    }
    return root;
}

constexpr std::array<uint32_t, 8> kSha256H0 = {
    0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
    0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u,
};

constexpr std::array<uint32_t, 64> kSha256K = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u,
    0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
    0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu,
    0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u,
    0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
    0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u,
    0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u,
    0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
    0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u,
};

inline uint32_t rotr32(uint32_t x, uint32_t n) {
    return (x >> n) | (x << (32 - n));
}

HandoffResult sendAction(const std::string &socketPath, std::string_view action) {
    if (socketPath.size() >= sizeof(sockaddr_un::sun_path)) {
        return HandoffResult::Busy;
    }

    int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        return isNoListenerErrno(errno) ? HandoffResult::NoListener : HandoffResult::Busy;
    }

    struct timeval tv {};
    tv.tv_sec = 0;
    tv.tv_usec = static_cast<suseconds_t>(kConnectTimeoutSec * 1'000'000.0);
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    struct sockaddr_un addr {};
    addr.sun_family = AF_UNIX;
    std::memcpy(addr.sun_path, socketPath.data(), socketPath.size() + 1);

    if (::connect(fd, reinterpret_cast<const struct sockaddr *>(&addr), sizeof(addr)) != 0) {
        const int err = errno;
        ::close(fd);
        return isNoListenerErrno(err) ? HandoffResult::NoListener : HandoffResult::Busy;
    }

    std::string payload(action);
    payload.push_back('\n');

    std::size_t sent = 0;
    while (sent < payload.size()) {
        const ssize_t n = ::send(
            fd,
            payload.data() + sent,
            payload.size() - sent,
            MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            const int err = errno;
            ::close(fd);
            return isNoListenerErrno(err) ? HandoffResult::NoListener : HandoffResult::Busy;
        }
        if (n == 0) {
            ::close(fd);
            return HandoffResult::Busy;
        }
        sent += static_cast<std::size_t>(n);
    }

    ::close(fd);
    return HandoffResult::Delivered;
}

void removeSocket(const std::string &path) {
    if (!path.empty()) {
        ::unlink(path.c_str());
    }
}

int openLock(const std::string &lockPath) {
    const int fd = ::open(lockPath.c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    if (fd < 0) {
        std::cerr << "[washi] single-instance guard unavailable: "
                  << std::strerror(errno) << '\n'
                  << std::flush;
    }
    return fd;
}

bool tryLock(int lockFd, int &outErrno) {
    while (true) {
        if (::flock(lockFd, LOCK_EX | LOCK_NB) == 0) {
            outErrno = 0;
            return true;
        }
        if (errno == EINTR) {
            continue;
        }
        outErrno = errno;
        if (isLockBusyErrno(outErrno)) {
            return false;
        }
        return false;
    }
}

}  // namespace

bool isValidAction(std::string_view action) {
    return action == kActivate || action == kNewNote || action == kNotesList ||
           action == kAutostart;
}

std::string actionFromArgs(const std::vector<std::string_view> &args) {
    bool hasNewNote = false;
    bool hasNotesList = false;
    bool hasAutostart = false;
    for (std::string_view arg : args) {
        if (arg == "--new-note") {
            hasNewNote = true;
        } else if (arg == "--notes-list") {
            hasNotesList = true;
        } else if (arg == "--autostart") {
            hasAutostart = true;
        }
    }
    if (hasNewNote) {
        return std::string(kNewNote);
    }
    if (hasNotesList) {
        return std::string(kNotesList);
    }
    if (hasAutostart) {
        return std::string(kAutostart);
    }
    return std::string(kActivate);
}

std::string actionFromArgv(int argc, const char *const *argv) {
    std::vector<std::string_view> args;
    if (argc > 0 && argv != nullptr) {
        args.reserve(static_cast<std::size_t>(argc));
        for (int i = 0; i < argc; ++i) {
            if (argv[i] != nullptr) {
                args.emplace_back(argv[i]);
            }
        }
    }
    return actionFromArgs(args);
}

std::string instanceKey(
    std::string_view channel,
    std::string_view desktopName,
    std::string_view appName) {
    std::string display = envOrEmpty("DISPLAY");
    if (display.empty()) {
        display = "no-display";
    }
    std::string key;
    key.reserve(channel.size() + desktopName.size() + appName.size() + display.size() + 3);
    key.append(channel);
    key.push_back(':');
    key.append(desktopName);
    key.push_back(':');
    key.append(appName);
    key.push_back(':');
    key.append(display);
    return key;
}

std::string sha256Hex(std::string_view data) {
    const uint64_t bitLen = static_cast<uint64_t>(data.size()) * 8ULL;
    std::vector<uint8_t> padded(data.begin(), data.end());
    padded.push_back(0x80);
    while ((padded.size() % 64) != 56) {
        padded.push_back(0x00);
    }
    for (int shift = 56; shift >= 0; shift -= 8) {
        padded.push_back(static_cast<uint8_t>((bitLen >> shift) & 0xFFu));
    }

    std::array<uint32_t, 8> h = kSha256H0;
    std::array<uint32_t, 64> w {};

    for (std::size_t offset = 0; offset < padded.size(); offset += 64) {
        for (std::size_t i = 0; i < 16; ++i) {
            const std::size_t j = offset + i * 4;
            w[i] = (static_cast<uint32_t>(padded[j]) << 24) |
                   (static_cast<uint32_t>(padded[j + 1]) << 16) |
                   (static_cast<uint32_t>(padded[j + 2]) << 8) |
                   static_cast<uint32_t>(padded[j + 3]);
        }
        for (std::size_t i = 16; i < 64; ++i) {
            const uint32_t w15 = w[i - 15];
            const uint32_t w2 = w[i - 2];
            const uint32_t s0 = rotr32(w15, 7) ^ rotr32(w15, 18) ^ (w15 >> 3);
            const uint32_t s1 = rotr32(w2, 17) ^ rotr32(w2, 19) ^ (w2 >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }

        uint32_t a = h[0];
        uint32_t b = h[1];
        uint32_t c = h[2];
        uint32_t d = h[3];
        uint32_t e = h[4];
        uint32_t f = h[5];
        uint32_t g = h[6];
        uint32_t hh = h[7];

        for (std::size_t i = 0; i < 64; ++i) {
            const uint32_t s1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
            const uint32_t ch = (e & f) ^ ((~e) & g);
            const uint32_t temp1 = hh + s1 + ch + kSha256K[i] + w[i];
            const uint32_t s0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
            const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const uint32_t temp2 = s0 + maj;

            hh = g;
            g = f;
            f = e;
            e = d + temp1;
            d = c;
            c = b;
            b = a;
            a = temp1 + temp2;
        }

        h[0] += a;
        h[1] += b;
        h[2] += c;
        h[3] += d;
        h[4] += e;
        h[5] += f;
        h[6] += g;
        h[7] += hh;
    }

    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.resize(64);
    for (std::size_t i = 0; i < 8; ++i) {
        const uint32_t word = h[i];
        for (int nibble = 0; nibble < 8; ++nibble) {
            out[i * 8 + static_cast<std::size_t>(nibble)] =
                kHex[(word >> ((7 - nibble) * 4)) & 0xFu];
        }
    }
    return out;
}

InstancePaths instancePaths(std::string_view key) {
    const std::string digest = sha256Hex(key).substr(0, 20);
    fs::path root = runtimeDir();
    fs::path socketPath = root / ("washi-" + digest + ".sock");
    fs::path lockPath = root / ("washi-" + digest + ".lock");
    if (socketPath.native().size() > kMaxSocketPathBytes) {
        root = fallbackRuntimeDir();
        socketPath = root / ("washi-" + digest + ".sock");
        lockPath = root / ("washi-" + digest + ".lock");
    }
    return InstancePaths{socketPath.string(), lockPath.string()};
}

InstanceClaim::InstanceClaim(
    std::string key,
    std::string socketPath,
    int listenerFd,
    bool isPrimary,
    int lockFd,
    bool delivered,
    bool guardAvailable,
    std::string pendingAction)
    : m_key(std::move(key)),
      m_socketPath(std::move(socketPath)),
      m_listenerFd(listenerFd),
      m_lockFd(lockFd),
      m_isPrimary(isPrimary),
      m_delivered(delivered),
      m_guardAvailable(guardAvailable),
      m_pendingAction(std::move(pendingAction)) {}

InstanceClaim::~InstanceClaim() {
    close(true);
}

InstanceClaim::InstanceClaim(InstanceClaim &&other) noexcept
    : m_key(std::move(other.m_key)),
      m_socketPath(std::move(other.m_socketPath)),
      m_listenerFd(std::exchange(other.m_listenerFd, -1)),
      m_lockFd(std::exchange(other.m_lockFd, -1)),
      m_isPrimary(std::exchange(other.m_isPrimary, false)),
      m_delivered(other.m_delivered),
      m_guardAvailable(other.m_guardAvailable),
      m_pendingAction(std::move(other.m_pendingAction)) {}

InstanceClaim &InstanceClaim::operator=(InstanceClaim &&other) noexcept {
    if (this != &other) {
        close(true);
        m_key = std::move(other.m_key);
        m_socketPath = std::move(other.m_socketPath);
        m_listenerFd = std::exchange(other.m_listenerFd, -1);
        m_lockFd = std::exchange(other.m_lockFd, -1);
        m_isPrimary = std::exchange(other.m_isPrimary, false);
        m_delivered = other.m_delivered;
        m_guardAvailable = other.m_guardAvailable;
        m_pendingAction = std::move(other.m_pendingAction);
    }
    return *this;
}

void InstanceClaim::unlinkSocket() {
    removeSocket(m_socketPath);
}

void InstanceClaim::stopListening() {
    if (m_listenerFd < 0) {
        return;
    }
    const int fd = std::exchange(m_listenerFd, -1);
    ::close(fd);
    removeSocket(m_socketPath);
}

void InstanceClaim::releaseLock() {
    if (m_lockFd < 0) {
        return;
    }
    const int fd = std::exchange(m_lockFd, -1);
    ::flock(fd, LOCK_UN);
    ::close(fd);
}

void InstanceClaim::close(bool releaseLockFlag) {
    stopListening();
    if (releaseLockFlag) {
        releaseLock();
    }
}

InstanceClaim claimSingleInstance(std::string_view key, std::string_view action) {
    InstancePaths paths;
    try {
        paths = instancePaths(key);
    } catch (const std::exception &exc) {
        std::cerr << "[washi] single-instance guard unavailable: " << exc.what()
                  << '\n'
                  << std::flush;
        return InstanceClaim(
            std::string(key), {}, -1, true, -1, true, false, {});
    }

    const auto deadline = std::chrono::steady_clock::now() +
                          std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                              std::chrono::duration<double>(kHandoffDeadlineSec));
    bool ownerSeen = false;
    bool handoffFailed = false;

    while (true) {
        const int lockFd = openLock(paths.lockPath);
        if (lockFd < 0) {
            if (ownerSeen) {
                std::cerr << "[washi] the ownership lock became unavailable while a "
                             "live instance was present; not starting a second instance\n"
                          << std::flush;
                return InstanceClaim(
                    std::string(key), paths.socketPath, -1, false, -1, false, false, {});
            }
            return InstanceClaim(
                std::string(key), paths.socketPath, -1, true, -1, true, false, {});
        }

        int lockErr = 0;
        const bool locked = tryLock(lockFd, lockErr);
        if (!locked && !isLockBusyErrno(lockErr)) {
            ::close(lockFd);
            if (ownerSeen) {
                std::cerr << "[washi] ownership lock failed while a live instance was "
                             "present: "
                          << std::strerror(lockErr) << '\n'
                          << std::flush;
                return InstanceClaim(
                    std::string(key), paths.socketPath, -1, false, -1, false, false, {});
            }
            std::cerr << "[washi] single-instance guard unavailable: "
                      << std::strerror(lockErr) << '\n'
                      << std::flush;
            return InstanceClaim(
                std::string(key), paths.socketPath, -1, true, -1, true, false, {});
        }

        if (locked) {
            const HandoffResult result = sendAction(paths.socketPath, action);
            if (result == HandoffResult::Delivered) {
                ::close(lockFd);
                return InstanceClaim(
                    std::string(key), paths.socketPath, -1, false, -1, true, true, {});
            }
            if (result == HandoffResult::Busy) {
                ::close(lockFd);
                ownerSeen = true;
                handoffFailed = true;
                if (std::chrono::steady_clock::now() >= deadline) {
                    std::cerr << "[washi] the running instance did not accept the request\n"
                              << std::flush;
                    return InstanceClaim(
                        std::string(key), paths.socketPath, -1, false, -1, false, true, {});
                }
                std::this_thread::sleep_for(kHandoffRetryDelay);
                continue;
            }

            if (paths.socketPath.size() >= sizeof(sockaddr_un::sun_path)) {
                std::cerr << "[washi] single-instance guard unavailable: socket path too long\n"
                          << std::flush;
                return InstanceClaim(
                    std::string(key), paths.socketPath, -1, true, lockFd, true, false, {});
            }

            const int listener = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
            if (listener < 0) {
                std::cerr << "[washi] single-instance guard unavailable: "
                          << std::strerror(errno) << '\n'
                          << std::flush;
                return InstanceClaim(
                    std::string(key), paths.socketPath, -1, true, lockFd, true, false, {});
            }

            removeSocket(paths.socketPath);
            struct sockaddr_un addr {};
            addr.sun_family = AF_UNIX;
            std::memcpy(addr.sun_path, paths.socketPath.data(), paths.socketPath.size() + 1);

            if (::bind(listener, reinterpret_cast<const struct sockaddr *>(&addr), sizeof(addr)) != 0 ||
                ::chmod(paths.socketPath.c_str(), 0600) != 0 ||
                ::listen(listener, kListenBacklog) != 0) {
                const int err = errno;
                ::close(listener);
                if (err == EADDRINUSE) {
                    const HandoffResult raceResult = sendAction(paths.socketPath, action);
                    if (raceResult == HandoffResult::Delivered) {
                        ::close(lockFd);
                        return InstanceClaim(
                            std::string(key), paths.socketPath, -1, false, -1, true, true, {});
                    }
                    if (raceResult == HandoffResult::Busy) {
                        ::close(lockFd);
                        ownerSeen = true;
                        handoffFailed = true;
                        if (std::chrono::steady_clock::now() >= deadline) {
                            std::cerr << "[washi] the running instance did not accept the request\n"
                                      << std::flush;
                            return InstanceClaim(
                                std::string(key), paths.socketPath, -1, false, -1, false, true, {});
                        }
                        std::this_thread::sleep_for(kHandoffRetryDelay);
                        continue;
                    }
                    ::close(lockFd);
                    continue;
                }
                removeSocket(paths.socketPath);
                std::cerr << "[washi] single-instance guard unavailable: "
                          << std::strerror(err) << '\n'
                          << std::flush;
                return InstanceClaim(
                    std::string(key), paths.socketPath, -1, true, lockFd, true, false, {});
            }

            const int flags = ::fcntl(listener, F_GETFL, 0);
            if (flags >= 0) {
                ::fcntl(listener, F_SETFL, flags | O_NONBLOCK);
            }
            return InstanceClaim(
                std::string(key),
                paths.socketPath,
                listener,
                true,
                lockFd,
                true,
                true,
                handoffFailed ? std::string(action) : std::string{});
        }

        ::close(lockFd);
        ownerSeen = true;
        const HandoffResult result = sendAction(paths.socketPath, action);
        if (result == HandoffResult::Delivered) {
            return InstanceClaim(
                std::string(key), paths.socketPath, -1, false, -1, true, true, {});
        }
        handoffFailed = true;
        if (std::chrono::steady_clock::now() >= deadline) {
            std::cerr << "[washi] the running instance did not accept the request\n"
                      << std::flush;
            return InstanceClaim(
                std::string(key), paths.socketPath, -1, false, -1, false, true, {});
        }
        std::this_thread::sleep_for(kHandoffRetryDelay);
    }
}

}  // namespace washi::single_instance
