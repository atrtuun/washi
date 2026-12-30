#include "focus_ring.h"

#include <QEvent>
#include <QFocusEvent>
#include <QKeyEvent>
#include <QObject>
#include <QPointer>
#include <QStyle>
#include <QVariant>

namespace washi::focus_ring {

namespace {

bool g_keyboardNavigation = false;
QPointer<QObject> g_eventFilter;

void setFocusProperty(QWidget *widget, bool visible) {
    if (!widget) {
        return;
    }
    if (widget->property(kKeyboardFocusProperty).toBool() == visible) {
        return;
    }
    widget->setProperty(kKeyboardFocusProperty, visible);
    if (QStyle *style = widget->style()) {
        style->unpolish(widget);
        style->polish(widget);
    }
    widget->update();
}

void refreshFocusedWidget() {
    if (QWidget *widget = QApplication::focusWidget()) {
        setFocusProperty(widget, g_keyboardNavigation);
    }
}

class FocusRingFilter : public QObject {
public:
    explicit FocusRingFilter(QObject *parent = nullptr) : QObject(parent) {}

protected:
    bool eventFilter(QObject *obj, QEvent *event) override {
        switch (event->type()) {
        case QEvent::KeyPress: {
            const auto *ke = static_cast<const QKeyEvent *>(event);
            if (ke->key() == Qt::Key_Tab || ke->key() == Qt::Key_Backtab) {
                setKeyboardNavigation(true);
            }
            break;
        }
        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonDblClick:
        case QEvent::WindowActivate:
            setKeyboardNavigation(false);
            break;
        case QEvent::FocusIn:
            if (auto *w = qobject_cast<QWidget *>(obj)) {
                if (!w->isWindow()) {
                    const auto reason = static_cast<const QFocusEvent *>(event)->reason();
                    if (reason == Qt::TabFocusReason || reason == Qt::BacktabFocusReason ||
                        reason == Qt::ShortcutFocusReason) {
                        setKeyboardNavigation(true);
                    } else if (reason == Qt::MouseFocusReason) {
                        setKeyboardNavigation(false);
                    }
                }
                setFocusProperty(w, g_keyboardNavigation);
            }
            break;
        case QEvent::FocusOut:
            if (auto *w = qobject_cast<QWidget *>(obj)) {
                setFocusProperty(w, false);
            }
            break;
        default:
            break;
        }
        return false;
    }
};

}  // namespace

void install(QApplication &app) {
    if (!g_eventFilter.isNull()) {
        return;
    }
    g_eventFilter = new FocusRingFilter(&app);
    app.installEventFilter(g_eventFilter);
    refreshFocusedWidget();
}

bool keyboardNavigationActive() {
    return g_keyboardNavigation;
}

void setKeyboardNavigation(bool active) {
    if (active == g_keyboardNavigation) {
        return;
    }
    g_keyboardNavigation = active;
    refreshFocusedWidget();
}

bool isFocusVisible(const QWidget *widget) {
    return g_keyboardNavigation && widget != nullptr && widget->hasFocus();
}

}  // namespace washi::focus_ring
