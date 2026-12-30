#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace washi::single_instance {

inline constexpr std::string_view kActivate = "activate";
inline constexpr std::string_view kNewNote = "new-note";
inline constexpr std::string_view kNotesList = "notes-list";
inline constexpr std::string_view kAutostart = "autostart";

enum class HandoffResult {
    Delivered,
    Busy,
    NoListener,
};

struct InstancePaths {
    std::string socketPath;
    std::string lockPath;
};

bool isValidAction(std::string_view action);
std::string actionFromArgv(int argc, const char *const *argv);
std::string actionFromArgs(const std::vector<std::string_view> &args);

std::string instanceKey(
    std::string_view channel,
    std::string_view desktopName,
    std::string_view appName);

std::string sha256Hex(std::string_view data);
InstancePaths instancePaths(std::string_view key);

class InstanceClaim {
public:
    InstanceClaim() = default;
    InstanceClaim(
        std::string key,
        std::string socketPath,
        int listenerFd,
        bool isPrimary,
        int lockFd = -1,
        bool delivered = true,
        bool guardAvailable = true,
        std::string pendingAction = {});
    ~InstanceClaim();

    InstanceClaim(const InstanceClaim &) = delete;
    InstanceClaim &operator=(const InstanceClaim &) = delete;
    InstanceClaim(InstanceClaim &&other) noexcept;
    InstanceClaim &operator=(InstanceClaim &&other) noexcept;

    const std::string &key() const noexcept { return m_key; }
    const std::string &socketPath() const noexcept { return m_socketPath; }
    int listenerFd() const noexcept { return m_listenerFd; }
    int lockFd() const noexcept { return m_lockFd; }
    bool isPrimary() const noexcept { return m_isPrimary; }
    bool delivered() const noexcept { return m_delivered; }
    bool guardAvailable() const noexcept { return m_guardAvailable; }
    const std::string &pendingAction() const noexcept { return m_pendingAction; }

    void unlinkSocket();
    void stopListening();
    void releaseLock();
    void close(bool releaseLockFlag = true);

private:
    std::string m_key;
    std::string m_socketPath;
    int m_listenerFd = -1;
    int m_lockFd = -1;
    bool m_isPrimary = false;
    bool m_delivered = true;
    bool m_guardAvailable = true;
    std::string m_pendingAction;
};

InstanceClaim claimSingleInstance(std::string_view key, std::string_view action);

}  // namespace washi::single_instance
