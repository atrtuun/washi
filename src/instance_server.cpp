#include "instance_server.h"

#include <QByteArray>

#include <algorithm>
#include <cerrno>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#include <utility>

namespace washi {

namespace {

constexpr int kReadTimeoutMs = 100;
constexpr std::size_t kMaxCommandBytes = 64;

QString readOneCommand(int connFd) {
    QByteArray data;
    data.reserve(static_cast<qsizetype>(kMaxCommandBytes));
    while (static_cast<std::size_t>(data.size()) < kMaxCommandBytes &&
           !data.contains('\n')) {
        struct pollfd pfd {connFd, POLLIN, 0};
        const int rc = ::poll(&pfd, 1, kReadTimeoutMs);
        if (rc < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }
        if (rc == 0) {
            break;
        }
        char buf[kMaxCommandBytes];
        const ssize_t n = ::recv(connFd, buf, sizeof(buf), 0);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }
        if (n == 0) {
            break;
        }
        data.append(buf, static_cast<qsizetype>(n));
    }

    const int nl = data.indexOf('\n');
    const QByteArray firstLine = (nl >= 0) ? data.left(nl) : data;
    return QString::fromLatin1(firstLine).trimmed();
}

}  // namespace

InstanceServer::InstanceServer(
    single_instance::InstanceClaim claim, QObject *parent)
    : QObject(parent), m_claim(std::move(claim)) {
    if (m_claim.listenerFd() >= 0) {
        m_notifier = new QSocketNotifier(
            m_claim.listenerFd(), QSocketNotifier::Read, this);
        connect(m_notifier, &QSocketNotifier::activated, this, &InstanceServer::onReady);
    }
}

InstanceServer::~InstanceServer() = default;

void InstanceServer::onReady() {
    handlePending();
}

std::vector<InstanceServer::PendingConn> InstanceServer::readPending() {
    std::vector<PendingConn> requests;
    const int listener = m_claim.listenerFd();
    if (listener < 0) {
        return requests;
    }

    while (true) {
        const int connFd = ::accept4(listener, nullptr, nullptr, SOCK_CLOEXEC);
        if (connFd < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }
        const QString command = readOneCommand(connFd);
        const QByteArray cmdAscii = command.toLatin1();
        if (single_instance::isValidAction(
                std::string_view(cmdAscii.constData(), static_cast<std::size_t>(cmdAscii.size())))) {
            requests.push_back(PendingConn{command, connFd});
        } else {
            ::close(connFd);
        }
    }
    return requests;
}

void InstanceServer::handlePending() {
    for (const PendingConn &req : readPending()) {
        emit actionReceived(req.action);
        ::close(req.fd);
    }
}

QStringList InstanceServer::processPendingActions() {
    QStringList actions;
    for (const PendingConn &req : readPending()) {
        actions.append(req.action);
        ::close(req.fd);
    }
    return actions;
}

void InstanceServer::stopListening() {
    if (m_claim.listenerFd() < 0) {
        return;
    }
    if (m_notifier) {
        m_notifier->setEnabled(false);
        m_notifier->deleteLater();
        m_notifier = nullptr;
    }
    m_claim.unlinkSocket();
    handlePending();
    m_claim.stopListening();
}

void InstanceServer::close() {
    stopListening();
    m_claim.releaseLock();
}

}  // namespace washi
