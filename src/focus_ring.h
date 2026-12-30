#pragma once

#include <QApplication>
#include <QWidget>

namespace washi::focus_ring {

inline constexpr const char *kKeyboardFocusProperty = "washiKeyboardFocus";

void install(QApplication &app);
bool keyboardNavigationActive();
void setKeyboardNavigation(bool active);
bool isFocusVisible(const QWidget *widget);

}  // namespace washi::focus_ring
