#include <QGuiApplication>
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
signals:
    void completed(const QVariantMap &values, const QString &error);
private:
    QProcess process;
};

int main(int argc, char **argv) {
    QGuiApplication app(argc,argv);
    app.setApplicationName("desktop-enhancer-settings");
    app.setDesktopFileName("desktop-enhancer");
    app.setWindowIcon(QIcon::fromTheme("preferences-desktop-effects"));
    Backend backend;
    QQmlApplicationEngine engine;
    engine.setInitialProperties({{"backend", QVariant::fromValue(&backend)}});
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty()) return 1;
    return app.exec();
}
#include "main.moc"
