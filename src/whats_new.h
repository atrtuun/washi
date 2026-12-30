#pragma once

#include <QMap>
#include <QString>
#include <optional>

namespace washi::whats_new {

struct Release {
    QString title;
    QString body;
};

const QMap<QString, Release> &defaultReleases();

std::optional<Release> pending(
    const std::optional<QString> &lastSeen,
    const QString &current,
    const QMap<QString, Release> &releases = defaultReleases());

}  // namespace washi::whats_new
