#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QQmlExtensionPlugin>
#include <qqml.h>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>

// 只在运行本脚本的 KWin 进程中注册插件目录，不改变其他应用的搜索路径。
class OpticsLoader : public QObject {
    Q_OBJECT
    const QString root = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
        + QStringLiteral("/kwin/scripts/enhancer-optics/contents/plugins");
    bool added = false;
public:
    OpticsLoader() {
        // 1. 插件扫描可能早于用户脚本启动，先补上插件目录。
        added = !QCoreApplication::libraryPaths().contains(root);
        if (added) QCoreApplication::addLibraryPath(root);

        // 2. 尊重用户的特效开关。只在当前会话请求加载，失败时原生模糊仍然有效。
        QTimer::singleShot(0, this, [] {
            QSettings config(QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation)
                             + QStringLiteral("/kwinrc"), QSettings::IniFormat);
            if (!config.value(QStringLiteral("Plugins/enhancer_opticsEnabled"), false).toBool()) return;
            const auto bus = QDBusConnection::sessionBus();
            auto call = QDBusMessage::createMethodCall(bus.baseService(), QStringLiteral("/Effects"),
                QStringLiteral("org.kde.kwin.Effects"), QStringLiteral("loadEffect"));
            call << QStringLiteral("enhancer_optics");
            bus.call(call, QDBus::NoBlock);
        });
    }
    ~OpticsLoader() override {
        if (added) QCoreApplication::removeLibraryPath(root);
    }
};

class LoaderPlugin final : public QQmlExtensionPlugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID QQmlExtensionInterface_iid)
public:
    void registerTypes(const char *uri) override {
        qmlRegisterType<OpticsLoader>(uri, 1, 0, "OpticsLoader");
    }
};
#include "Loader.moc"
