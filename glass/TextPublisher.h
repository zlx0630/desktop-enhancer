#pragma once

#include "TextAreas.h"
#include <KWayland/Client/surface.h>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QGuiApplication>
#include <QEvent>
#include <QTimer>

namespace GlassText {
// 只观察正在显示的玻璃窗口。Qt 布局不变时不发送消息，也不请求新帧。
class Publisher final : public QObject {
public:
    explicit Publisher(QObject *parent) : QObject(parent) {
        qGuiApp->installEventFilter(this);
        for (auto *window : QGuiApplication::allWindows()) {
            if (window->isVisible()) watch(qobject_cast<QQuickWindow *>(window));
        }
    }

private:
    // 同一个宿主可能先后创建多个弹窗，关闭时按表面编号撤销旧布局。
    struct Layout {
        uint surface = 0;
        QList<int> areas;
    };
    QHash<QQuickWindow *, Layout> visible;

    bool eventFilter(QObject *object, QEvent *event) override {
        if (event->type() == QEvent::Show) watch(qobject_cast<QQuickWindow *>(object));
        return false;
    }

    void watch(QQuickWindow *window) {
        // 1. 桌面壁纸和顶栏已有独立处理，不能在它们的每一帧遍历组件。
        if (!window || visible.contains(window) || window->inherits("DesktopView") || window->inherits("PanelView")) return;
        visible.insert(window, {});
        auto *throttle = new QTimer(window);
        throttle->setSingleShot(true);
        throttle->setInterval(33);
        const auto sync = [this, window] {
            if (!window->isVisible()) return;
            auto *surface = KWayland::Client::Surface::fromWindow(window);
            if (!surface) return;
            // 2. 只比较几何，列表换行、缩放或滚动后才更新合成器。
            auto &last = visible[window];
            auto areas = layout(window);
            if (last.surface == surface->id() && last.areas == areas) return;
            if (last.surface && last.surface != surface->id()) publish(last.surface, {});
            last = {surface->id(), std::move(areas)};
            publish(last.surface, last.areas);
        };
        connect(throttle, &QTimer::timeout, this, sync);
        connect(window, &QQuickWindow::afterAnimating, this, [this, window, throttle, sync] {
            if (!window->isVisible()) return;
            // 首帧立即同步避免取样缺布局，后续滚动和动画合并到 ~30Hz。
            if (visible[window].surface == 0) {
                throttle->stop();
                sync();
            } else if (!throttle->isActive()) {
                throttle->start();
            }
        });
        // 3. 隐藏但复用的窗口下次显示时会重新提交表面。
        connect(window, &QWindow::visibleChanged, this, [this, window, throttle](bool shown) {
            if (!shown) {
                throttle->stop();
                clear(window);
            }
        });
        connect(window, &QObject::destroyed, this, [this, window, throttle] {
            throttle->stop();
            clear(window);
            visible.remove(window);
        });
    }

    void clear(QQuickWindow *window) {
        auto &last = visible[window];
        if (last.surface) publish(last.surface, {});
        last = {};
    }

    void publish(uint surface, const QList<int> &areas) {
        auto message = QDBusMessage::createTargetedSignal(QStringLiteral("org.kde.KWin"),
            QStringLiteral("/DesktopEnhancer"), QStringLiteral("org.desktopenhancer.Desktop.Optics"), QStringLiteral("TextAreas"));
        message << surface << QVariant::fromValue(areas);
        QDBusConnection::sessionBus().send(message);
    }
};
}
