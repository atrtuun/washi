#include "whats_new.h"

#include <QList>
#include <QPair>
#include <algorithm>

namespace washi::whats_new {

namespace {

std::optional<QList<int>> parseVersion(const QString &version) {
    if (version.isEmpty()) {
        return std::nullopt;
    }
    const QStringList parts = version.split(QLatin1Char('.'));
    QList<int> nums;
    nums.reserve(parts.size());
    for (const QString &part : parts) {
        bool ok = false;
        const int v = part.toInt(&ok);
        if (!ok) {
            return std::nullopt;
        }
        nums.append(v);
    }
    return nums;
}

}  // namespace

const QMap<QString, Release> &defaultReleases() {
    static const QMap<QString, Release> kEmpty;
    return kEmpty;
}

std::optional<Release> pending(
    const std::optional<QString> &lastSeen,
    const QString &current,
    const QMap<QString, Release> &releases) {
    const auto now = parseVersion(current);
    if (!now.has_value()) {
        return std::nullopt;
    }

    QList<int> since;
    if (lastSeen.has_value() && !lastSeen->isEmpty()) {
        const auto parsed = parseVersion(*lastSeen);
        if (!parsed.has_value()) {
            return std::nullopt;
        }
        since = *parsed;
    }

    QList<QPair<QList<int>, Release>> missed;
    for (auto it = releases.cbegin(); it != releases.cend(); ++it) {
        const auto ver = parseVersion(it.key());
        if (!ver.has_value()) {
            continue;
        }
        if (std::lexicographical_compare(since.cbegin(), since.cend(), ver->cbegin(), ver->cend()) &&
            !std::lexicographical_compare(now->cbegin(), now->cend(), ver->cbegin(), ver->cend())) {
            missed.append({*ver, it.value()});
        }
    }

    if (missed.isEmpty()) {
        return std::nullopt;
    }

    std::sort(
        missed.begin(),
        missed.end(),
        [](const QPair<QList<int>, Release> &a, const QPair<QList<int>, Release> &b) {
            return std::lexicographical_compare(
                b.first.cbegin(), b.first.cend(), a.first.cbegin(), a.first.cend());
        });

    if (missed.size() == 1) {
        return missed.first().second;
    }

    QString combinedBody;
    for (const auto &entry : missed) {
        combinedBody += QStringLiteral("<p><b>%1</b></p>%2").arg(entry.second.title, entry.second.body);
    }
    return Release{missed.first().second.title, combinedBody};
}

}  // namespace washi::whats_new
