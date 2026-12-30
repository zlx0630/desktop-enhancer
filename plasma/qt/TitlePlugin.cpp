#include "../../glass/TextPublisher.h"
#include "TaskSource.h"
#include <QDBusConnection>
#include <QGuiApplication>
#include <QQmlExtensionPlugin>
#include <QQuickWindow>
#include <QWindow>
#include <qqml.h>

void registerPanelBackdrop(const char *uri);
void initializePanelBackdrop(QQmlEngine *engine);

// 只连接当前 Plasma 进程自己的提示服务，外部程序无法通过广播伪造窗口。
class PanelOsd : public QObject {
    Q_OBJECT
public:
    PanelOsd() {
        // 1. 单独运行组件或宿主未提供提示服务时，保持系统原有行为。
        auto *service = QDBusConnection::sessionBus().objectRegisteredAt(QStringLiteral("/org/kde/osdService"));
        if (!service) return;

        // 2. Plasma 先发信号再显示窗口。排队到同一线程的下一轮，仅读取最终状态。
        connect(service, SIGNAL(osdProgress(QString,int,int,QString)), this, SLOT(present()), Qt::QueuedConnection);
        connect(service, SIGNAL(osdText(QString,QString)), this, SLOT(present()), Qt::QueuedConnection);

        // 3. 监听系统电源档位切换（Fn+Q 或电源托盘），驱动顶栏时钟胶囊语义流光。
        QDBusConnection::systemBus().connect(
            QStringLiteral("org.freedesktop.UPower.PowerProfiles"),
            QStringLiteral("/org/freedesktop/UPower/PowerProfiles"),
            QStringLiteral("org.freedesktop.DBus.Properties"),
            QStringLiteral("PropertiesChanged"),
            this,
            SLOT(onPowerPropertiesChanged(QString,QVariantMap,QStringList)));
    }

signals:
    void presented(QObject *popup);
    void powerProfileChanged(const QString &profile);

private slots:
    /**
     * 仅在系统发出提示时查找可见的原生 OSD，重复事件不重新处理已经收起的窗口。
     */
    void present() {
        // 不保存宿主窗口指针，组件卸载或提示窗口重建后仍使用当前窗口。
        for (auto *window : QGuiApplication::allWindows()) {
            if (window->isVisible() && window->inherits("OsdWindow")) {
                emit presented(window);
                return;
            }
        }
    }

    /**
     * 仅在 ActiveProfile 实际发生变化时向顶栏发送档位名。
     */
    void onPowerPropertiesChanged(const QString &iface, const QVariantMap &changed, const QStringList &) {
        if (iface != QStringLiteral("org.freedesktop.UPower.PowerProfiles")) return;
        const auto it = changed.constFind(QStringLiteral("ActiveProfile"));
        if (it == changed.constEnd()) return;
        const auto profile = it.value().toString();
        if (profile.isEmpty() || profile == lastProfile) return;
        lastProfile = profile;
        emit powerProfileChanged(profile);
    }

private:
    QString lastProfile;
};

class TitlePlugin : public QQmlExtensionPlugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID QQmlExtensionInterface_iid)
public:
    void registerTypes(const char *uri) override {
        registerWindowTitle(uri);
        registerPanelBackdrop(uri);
        qmlRegisterType<PanelOsd>(uri, 1, 0, "PanelOsd");
    }
    void initializeEngine(QQmlEngine *engine, const char *) override {
        // 让 Plasma 延迟创建的日历、托盘和启动器直接使用原生文字，避免逐个遍历、重绑列表项。
        if (QGuiApplication::applicationName() == QStringLiteral("plasmashell")) {
            QQuickWindow::setTextRenderType(QQuickWindow::NativeTextRendering);
            static auto *publisher = new GlassText::Publisher(qGuiApp);
            Q_UNUSED(publisher)
        }
        initializePanelBackdrop(engine);
    }
};
#include "TitlePlugin.moc"
