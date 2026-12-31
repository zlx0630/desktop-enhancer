#pragma once

#include <QFileSystemWatcher>
#include <QHash>
#include <QVariantMap>
#include <activityinfo.h>
#include <tasksmodel.h>
#include <virtualdesktopinfo.h>
#include <memory>

// 两个插件加载同一个动态库，所有任务和桌面对象只由 Plasma 界面线程持有。
class TaskSource : public QObject {
    Q_OBJECT
public:
    TaskManager::ActivityInfo activity;
    TaskManager::VirtualDesktopInfo desktop;
    TaskManager::TasksModel windows;

    /**
     * 按组件的实际生命周期共享任务源，最后一位使用者退出时释放监听。
     * @return 同一个 Plasma 进程内的全屏幕、全桌面任务模型
     */
    static std::shared_ptr<TaskSource> acquire();

    bool titleEnabled() const { return showTitle; }
    bool islandEnabled() const { return showIsland; }
    bool taskProgressEnabled() const { return showTaskProgress; }
    /**
     * 查询指定应用的后台进度（0..1）。本应用优先，无匹配时返回其它应用中最高的进度。
     * @param appId 当前窗口的 AppId 或 StorageId
     * @param own 输出是否为当前窗口所属应用的进度
     * @return 无活动进度时返回 -1.0
     */
    double progressForApp(const QString &appId, bool &own) const;

signals:
    void titleEnabledChanged();
    void islandEnabledChanged();
    void taskProgressEnabledChanged();
    void taskProgressChanged();

private slots:
    void onLauncherUpdate(const QString &appUri, const QVariantMap &properties);

private:
    TaskSource();
    void reloadSettings();
    static QString normalizeAppId(const QString &raw);

    /**
     * 原子替换配置后，文件监听随旧文件一并失效，需要重新绑定新路径。
     */
    QFileSystemWatcher watcher;
    QString optionsPath;
    /**
     * 按规范化应用 ID 保存 Unity LauncherEntry 报告的活动进度（0..1）。
     */
    QHash<QString, double> appProgress;
    /**
     * 仅保留影响面板的选项，其他模块的设置变更不触发界面刷新。
     */
    bool showTitle = true;
    bool showIsland = true;
    bool showTaskProgress = true;
};

void registerIslandCore(const char *uri);
void registerWindowTitle(const char *uri);
