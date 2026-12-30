#pragma once

#include "single_instance.h"

#include <QObject>
#include <QSocketNotifier>
#include <QString>
#include <QStringList>

namespace washi {

class InstanceServer : public QObject {
    Q_OBJECT
public:
    explicit InstanceServer(
        single_instance::InstanceClaim claim,
        QObject *parent = nullptr);
    ~InstanceServer() override;

    const single_instance::InstanceClaim &claim() const noexcept { return m_claim; }
    QStringList processPendingActions();

public slots:
    void stopListening();
    void close();

signals:
    void actionReceived(const QString &action);

private slots:
    void onReady();

private:
    struct PendingConn {
        QString action;
        int fd = -1;
    };

    std::vector<PendingConn> readPending();
    void handlePending();

    single_instance::InstanceClaim m_claim;
    QSocketNotifier *m_notifier = nullptr;
};

}  // namespace washi
