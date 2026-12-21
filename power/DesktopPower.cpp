#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusPendingReply>
#include <QDBusServiceWatcher>
#include <QDBusVariant>
#include <QTimer>
#include <qqml.h>
#include "desktop-kwin/src/power.rs.h"

// KWin 进程内只监听状态改变。节能条件不会改写 kwinrc，也不控制第三方效果。
class DesktopPower : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool fullScreen READ fullScreen WRITE setFullScreen NOTIFY fullScreenChanged)

public:
    DesktopPower() {
        // 1. 全屏切换和应用失焦可能连续发生，合并后再更新装饰动画。
        settle.setSingleShot(true);
        settle.setInterval(180);
        connect(&settle, &QTimer::timeout, this, &DesktopPower::syncEffects);
        settle.start();

        // 2. 从总线订阅供电变化，首次启动及 UPower 重启后异步读取状态。
        if (!policy.battery) return;
        auto bus = QDBusConnection::systemBus();
        bus.connect(service, path, "org.freedesktop.DBus.Properties", "PropertiesChanged",
                    this, SLOT(powerChanged(QString,QVariantMap,QStringList)));
        auto watcher = new QDBusServiceWatcher(service, bus, QDBusServiceWatcher::WatchForRegistration, this);
        connect(watcher, &QDBusServiceWatcher::serviceRegistered, this, &DesktopPower::readPower);
        readPower();
    }

    bool fullScreen() const { return fullscreen; }
    void setFullScreen(bool value) {
        if (value == fullscreen) return;
        fullscreen = value;
        emit fullScreenChanged();
        settle.start();
    }

signals:
    void fullScreenChanged();

private slots:
    /**
     * 只响应 UPower 设备供电状态，忽略充电量等高频变化。
     * @param iface 总线接口名
     * @param changed 本次更新的属性
     * @param invalid 需要重新查询的属性
     */
    void powerChanged(const QString &iface, const QVariantMap &changed, const QStringList &invalid) {
        if (iface != service) return;
        if (changed.contains("OnBattery")) {
            ++revision;
            battery = changed.value("OnBattery").toBool();
            settle.start();
        } else if (invalid.contains("OnBattery")) {
            readPower();
        }
    }

private:
    /**
     * 异步拉取供电状态。服务不可用时保留已有状态，过期响应不得覆盖新事件。
     */
    void readPower() {
        auto request = QDBusMessage::createMethodCall(service, path, "org.freedesktop.DBus.Properties", "Get");
        request << service << QStringLiteral("OnBattery");
        auto watcher = new QDBusPendingCallWatcher(QDBusConnection::systemBus().asyncCall(request, 1500), this);
        connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, seen = ++revision, watcher] {
            QDBusPendingReply<QDBusVariant> reply = *watcher;
            watcher->deleteLater();
            if (seen != revision || reply.isError()) return;
            battery = reply.value().variant().toBool();
            settle.start();
        });
    }

    /**
     * 比对本项目四项效果与合成器实际状态，按需切换。保持桌面布局和原生动画不变。
     */
    void syncEffects() {
        // 1. 从 KWin 自身的会话总线按需读取，一次切换只查询一次。
        const auto mask = desktop_power::active_mask(policy, battery, fullscreen);
        if (mask == applied) return;
        auto request = QDBusMessage::createMethodCall("org.kde.KWin", "/Effects",
                                                      "org.freedesktop.DBus.Properties", "Get");
        request << QStringLiteral("org.kde.kwin.Effects") << QStringLiteral("loadedEffects");
        auto bus = QDBusConnection::sessionBus();
        auto watcher = new QDBusPendingCallWatcher(bus.asyncCall(request, 1500), this);
        connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, mask, bus] {
            QDBusPendingReply<QDBusVariant> reply = *watcher;
            watcher->deleteLater();
            if (reply.isError() || mask != desktop_power::active_mask(policy, battery, fullscreen)) return;
            const auto loaded = reply.value().variant().toStringList();

            // 2. 顺序与 Rust 策略位相同，排队处理以避开窗口事件回调。
            const QStringList names{"draginset", "screenpass", "softfocusrise", "wallfocus"};
            for (int i = 0; i < names.size(); ++i) {
                const bool enabled = mask & (1 << i);
                if (loaded.contains(names[i]) == enabled) continue;
                auto call = QDBusMessage::createMethodCall("org.kde.KWin", "/Effects", "org.kde.kwin.Effects",
                    enabled ? "loadEffect" : "unloadEffect");
                call << names[i];
                bus.asyncCall(call);
            }
            applied = mask;
        });
    }

    const QString service = QStringLiteral("org.freedesktop.UPower");
    const QString path = QStringLiteral("/org/freedesktop/UPower");
    const desktop_power::Policy policy = desktop_power::load_policy();
    QTimer settle;
    // 供电事件序号用于丢弃延迟返回的旧值。
    quint64 revision = 0;
    // 首次加载时尚未同步过任何效果。
    int applied = -1;
    bool battery = false;
    bool fullscreen = false;
};

void registerDesktopPower(const char *uri) {
    qmlRegisterType<DesktopPower>(uri, 1, 0, "DesktopPower");
}
#include "DesktopPower.moc"
