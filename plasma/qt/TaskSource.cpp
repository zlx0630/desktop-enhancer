#include "TaskSource.h"
#include "desktop-plasma/src/settings.rs.h"

#include <QDBusConnection>
#include <QFileInfo>
#include <algorithm>

#include <QCoreApplication>
#include <QQmlEngine>
#include <QThread>

std::shared_ptr<TaskSource> TaskSource::acquire() {
    Q_ASSERT(QThread::currentThread() == QCoreApplication::instance()->thread());
    static std::weak_ptr<TaskSource> current;
    if (auto existing = current.lock()) return existing;

    auto source = std::shared_ptr<TaskSource>(new TaskSource);
    current = source;
    return source;
}

TaskSource::TaskSource() {
    // 1. 通知可以定位其他屏幕和虚拟桌面上的窗口，标题过滤仅应用于各自的代理。
    windows.setGroupMode(TaskManager::TasksModel::GroupDisabled);
    windows.setSortMode(TaskManager::TasksModel::SortVirtualDesktop);
    windows.setFilterByVirtualDesktop(false);
    windows.setFilterByCurrentVirtualDesktop(false);
    windows.setFilterByScreen(false);
    windows.setFilterByActivity(false);

    // 2. QML 可读取共享的模型，生命周期仍由各个原生组件共同管理。
    QQmlEngine::setObjectOwnership(&windows, QQmlEngine::CppOwnership);

    // 3. 两屏和灵动岛只监听一份配置。配置不存在时暂时监听其父目录。
    const auto path = desktop_panel::options_path();
    optionsPath = QString::fromUtf8(path.data(), path.size());
    connect(&watcher, &QFileSystemWatcher::fileChanged, this, &TaskSource::reloadSettings);
    connect(&watcher, &QFileSystemWatcher::directoryChanged, this, &TaskSource::reloadSettings);
    reloadSettings();

    // 4. 订阅 Unity LauncherEntry 进度信号（Chrome/Dolphin 等），无总线时静默跳过。
    auto session = QDBusConnection::sessionBus();
    if (session.isConnected()) {
        session.connect(QString(), QString(),
                        QStringLiteral("com.canonical.Unity.LauncherEntry"),
                        QStringLiteral("Update"),
                        this, SLOT(onLauncherUpdate(QString,QVariantMap)));
    }
}

QString TaskSource::normalizeAppId(const QString &raw) {
    QString id = raw.trimmed().toLower();
    if (id.startsWith(QLatin1String("application://"))) id = id.mid(14);
    if (id.endsWith(QLatin1String(".desktop"))) id.chop(8);
    return id;
}

double TaskSource::progressForApp(const QString &appId, bool &own) const {
    own = false;
    if (!showTaskProgress || appProgress.isEmpty()) return -1.0;
    const QString key = normalizeAppId(appId);
    if (!key.isEmpty()) {
        const auto it = appProgress.constFind(key);
        if (it != appProgress.cend()) {
            own = true;
            return it.value();
        }
    }
    double best = -1.0;
    for (auto it = appProgress.cbegin(); it != appProgress.cend(); ++it) {
        if (it.value() > best) best = it.value();
    }
    return best;
}

void TaskSource::onLauncherUpdate(const QString &appUri, const QVariantMap &properties) {
    const QString key = normalizeAppId(appUri);
    if (key.isEmpty()) return;
    const bool visible = properties.value(QStringLiteral("progress-visible")).toBool();
    const double raw = properties.value(QStringLiteral("progress")).toDouble();
    bool changed = false;
    if (visible && raw > 0.0 && raw < 1.0) {
        const double value = std::clamp(raw, 0.0, 1.0);
        auto it = appProgress.find(key);
        if (it == appProgress.end() || std::abs(it.value() - value) >= 0.002) {
            appProgress.insert(key, value);
            changed = true;
        }
    } else if (properties.contains(QStringLiteral("progress-visible")) || properties.contains(QStringLiteral("progress"))) {
        changed = appProgress.remove(key) > 0;
    }
    if (changed) emit taskProgressChanged();
}

/**
 * 重新绑定被原子替换的文件，并从同一份配置分别更新各个组件的开关。
 */
void TaskSource::reloadSettings() {
    // 1. 先恢复监听再读取，连续保存时不会漏掉最新配置。
    if (!optionsPath.isEmpty() && !watcher.files().contains(optionsPath)) {
        const auto dir = QFileInfo(optionsPath).absolutePath();
        if (watcher.addPath(optionsPath)) {
            if (watcher.directories().contains(dir)) watcher.removePath(dir);
        } else if (!watcher.directories().contains(dir)) {
            watcher.addPath(dir);
        }
    }

    // 2. 只通知实际切换的组件，保持其他面板和当前未读状态。
    const auto settings = desktop_panel::load_options();
    if (showTitle != settings.show_title) {
        showTitle = settings.show_title;
        emit titleEnabledChanged();
    }
    if (showIsland != settings.message_island) {
        showIsland = settings.message_island;
        emit islandEnabledChanged();
    }
    if (showTaskProgress != settings.task_progress) {
        showTaskProgress = settings.task_progress;
        emit taskProgressEnabledChanged();
        emit taskProgressChanged();
    }
}
