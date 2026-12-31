#include "../../glass/TextPublisher.h"
#include <KWindowEffects>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QQuickWindow>
#include <QIcon>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QQmlApplicationEngine>

// 设置窗口仅在打开时运行。Rust 后端与界面同目录，保存过程不阻塞 UI。
class Backend final : public QObject {
    Q_OBJECT
public:
    Backend() {
        connect(&process, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
            const auto reply = QJsonDocument::fromJson(process.readAllStandardOutput());
            if (status != QProcess::NormalExit || code != 0 || !reply.isObject()) {
                auto error = QString::fromUtf8(process.readAllStandardError()).trimmed();
                emit completed({}, error.isEmpty() ? QStringLiteral("Failed to read settings") : error);
                return;
            }
            emit completed(reply.object().toVariantMap(), {});
        });
        connect(&process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart) emit completed({}, process.errorString());
        });
    }
    /**
     * 通过标准输入传递设置，避免用户内容进入命令行。
     * @param changes 空对象请求读取，非空对象提交原值和目标值。
     */
    Q_INVOKABLE void request(const QVariantMap &changes) {
        if (process.state() != QProcess::NotRunning) return;
        process.start(QCoreApplication::applicationDirPath() + "/desktop-enhancer",
                      QStringList{changes.isEmpty() ? "--read" : "--apply"});
        if (!changes.isEmpty()) process.write(QJsonDocument::fromVariant(changes).toJson(QJsonDocument::Compact));
        process.closeWriteChannel();
    }
    /**
     * 向 KWin 光学插件发送一次预览信号，依次试播左/右桌面边界光晕与底部电源脉冲。
     */
    Q_INVOKABLE void previewOptics() {
        auto session = QDBusConnection::sessionBus();
        if (!session.isConnected()) return;
        session.send(QDBusMessage::createSignal(
            QStringLiteral("/DesktopEnhancer"),
            QStringLiteral("org.desktopenhancer.Desktop.Optics"),
            QStringLiteral("PreviewEdge")));
    }
signals:
    void completed(const QVariantMap &values, const QString &error);
private:
    QProcess process;
};

int main(int argc, char **argv) {
    QGuiApplication app(argc,argv);
    // 设置窗口沿用桌面字体，文字渲染与面板保持一致。
    QQuickWindow::setTextRenderType(QQuickWindow::NativeTextRendering);
    app.setApplicationName("desktop-enhancer-settings");
    if (QDBusConnection::sessionBus().registerService(QStringLiteral("org.desktopenhancer.Desktop.Settings")))
        new GlassText::Publisher(&app);
    app.setDesktopFileName("desktop-enhancer");
    app.setWindowIcon(QIcon::fromTheme("preferences-desktop-effects"));
    Backend backend;
    QQmlApplicationEngine engine;
    engine.setInitialProperties({{"backend", QVariant::fromValue(&backend)}});
    // 1. 提前订阅 Wayland 异步公布的模糊能力，等配置读回再由共享组件提交遮罩。
    if (app.platformName() == "wayland") KWindowEffects::isEffectAvailable(KWindowEffects::BlurBehind);

    // 2. 保留内嵌界面，按安装前缀解析相对导入，使材质更新后下次打开即可生效。
    const auto shared = QDir::cleanPath(app.applicationDirPath() + "/../share/desktop-enhancer/");
    QFile view(":/settings/qt/Main.qml");
    if (QFile::exists(shared + "/glass/LiquidGlass.qml") && view.open(QIODevice::ReadOnly)) {
        engine.loadData(view.readAll(), QUrl::fromLocalFile(shared + "/settings/qt/Main.qml"));
    } else {
        // 3. 单独运行构建目录中的程序时使用内嵌材质，此时无需加载模糊插件。
        engine.load(QUrl("qrc:/settings/qt/Main.qml"));
    }
    if (engine.rootObjects().isEmpty()) return 1;
    return app.exec();
}
#include "main.moc"
