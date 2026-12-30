// SPDX-License-Identifier: GPL-3.0-or-later
#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusVariant>
#include <QQmlExtensionPlugin>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>
#include <qqml.h>

// 用户目录不在 KWin 默认的特效搜索路径中。只让当前进程发现这个脚本的插件。
class LocalCorners : public QObject {
    Q_OBJECT
    const QString path = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
        + QStringLiteral("/kwin/scripts/enhancer-tilecorners/contents/plugins");
    const QString original = QStringLiteral("kwin4_effect_shapecorners");
    const QString local = QStringLiteral("kwin4_effect_tilecorners");
    const QString iface = QStringLiteral("org.kde.kwin.Effects");
    bool added = false;

    /**
     * 只调用本进程已注册的 KWin 特效接口，异步读取结果，不阻塞场景绘制。
     */
    QDBusPendingCallWatcher *request(const QString &interface, const QString &method, const QVariantList &args) {
        auto bus = QDBusConnection::sessionBus();
        auto message = QDBusMessage::createMethodCall(bus.baseService(), QStringLiteral("/Effects"), interface, method);
        message.setArguments(args);
        return new QDBusPendingCallWatcher(bus.asyncCall(message, 3000), this);
    }

    /**
     * 登录时特效扫描可能先于脚本，补载一次。已启用原版时不同时绘制两套圆角。
     */
    void activate() {
        // 1. 尊重用户的开关。单独注册搜索目录时不改变当前正在运行的特效。
        const QSettings config(QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation)
                               + QStringLiteral("/kwinrc"), QSettings::IniFormat);
        if (!config.value(QStringLiteral("Plugins/kwin4_effect_tilecornersEnabled"), false).toBool()
            || config.value(QStringLiteral("Plugins/kwin4_effect_shapecornersEnabled"), true).toBool()) return;
        auto *status = request(QStringLiteral("org.freedesktop.DBus.Properties"), QStringLiteral("Get"),
                               {iface, QStringLiteral("loadedEffects")});
        connect(status, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *job) {
            QDBusPendingReply<QDBusVariant> reply = *job;
            job->deleteLater();
            if (reply.isError()) {
                qWarning() << "LocalCorners: 读取当前特效失败" << reply.error().name();
                return;
            }
            const auto active = reply.value().variant().toStringList();
            if (active.contains(original) || active.contains(local)) return;

            // 2. KWin 校验原生插件版本，版本不匹配或插件缺失时回到系统圆角。
            auto *load = request(iface, QStringLiteral("loadEffect"), {local});
            connect(load, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *result) {
                QDBusPendingReply<bool> loaded = *result;
                result->deleteLater();
                if (loaded.isError() || loaded.value()) return;
                qWarning() << "LocalCorners: 分屏特效不可用，尝试系统圆角";
                auto *fallback = request(iface, QStringLiteral("loadEffect"), {original});
                connect(fallback, &QDBusPendingCallWatcher::finished, fallback, &QObject::deleteLater);
            });
        });
    }

public:
    LocalCorners() {
        added = !QCoreApplication::libraryPaths().contains(path);
        if (added) QCoreApplication::addLibraryPath(path);
        QTimer::singleShot(0, this, &LocalCorners::activate);
    }
    ~LocalCorners() override {
        if (added) QCoreApplication::removeLibraryPath(path);
    }
};

class LocalCornersPlugin final : public QQmlExtensionPlugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID QQmlExtensionInterface_iid)
public:
    void registerTypes(const char *uri) override {
        qmlRegisterType<LocalCorners>(uri, 1, 0, "LocalCorners");
    }
};
#include "LocalCorners.moc"
