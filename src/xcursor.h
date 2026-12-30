#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace washi::xcursor {

struct CursorResources {
    std::optional<int> size;
    std::optional<std::string> theme;
};

struct CursorResult {
    int size = 0;
    std::optional<std::string> theme;
};

CursorResources parseCursorResources(std::string_view text);
std::optional<int> parseXftDpi(std::string_view text);
std::optional<int> physicalCursorSize(
    std::optional<int> size,
    std::optional<int> dpi,
    std::optional<int> logicalSize);

std::optional<std::string> waylandSocketPath();
std::optional<int> waylandMaxOutputScale();

std::optional<CursorResult> adoptSessionCursor(
    bool isAutostart,
    std::optional<double> timeoutSec = std::nullopt);

}  // namespace washi::xcursor
