#pragma once

#include <QFileSystemWatcher>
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

signals:
    void titleEnabledChanged();
    void islandEnabledChanged();

private:
    TaskSource();
    void reloadSettings();

    /**
     * 原子替换配置后，文件监听随旧文件一并失效，需要重新绑定新路径。
     */
    QFileSystemWatcher watcher;
    QString optionsPath;
    /**
     * 仅保留影响面板的选项，其他模块的设置变更不触发界面刷新。
     */
    bool showTitle = true;
    bool showIsland = true;
};

void registerIslandCore(const char *uri);
void registerWindowTitle(const char *uri);
