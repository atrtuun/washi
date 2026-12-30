#pragma once

#include <QString>
#include <optional>

namespace washi::motion {

bool reducedMotionEnabled();
void clearCache();

/// Helper exposed for testing KDE animation config parsing cleanly.
std::optional<bool> parseKdeGlobalsReducedMotion(const QString &iniText);

}  // namespace washi::motion
