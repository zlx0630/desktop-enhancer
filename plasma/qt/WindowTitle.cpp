#include <qqml.h>
#include <QRect>
#include <QPainterPath>
#include <QRegion>
#include <vector>
#include <QDateTime>
#include <QIcon>
#include "TaskSource.h"
#include <QTimer>
#include <abstracttasksmodel.h>
#include <taskfilterproxymodel.h>
#include "desktop-plasma/src/window/mod.rs.h"

using Role = TaskManager::AbstractTasksModel;
using Tasks = TaskManager::TaskFilterProxyModel;

// 每屏只保留各自的过滤视图。Rust 只接收快照，Qt 对象和持久索引始终留在界面线程。
class WindowTitle : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool enabled READ enabled NOTIFY settingsChanged)
    Q_PROPERTY(QAbstractItemModel *taskSource READ taskSource CONSTANT)
    Q_PROPERTY(QRect screenRect READ screenRect WRITE setScreenRect NOTIFY screenChanged)
    Q_PROPERTY(QString caption READ caption NOTIFY changed)
    Q_PROPERTY(QVariant icon READ icon NOTIFY changed)
    Q_PROPERTY(bool glassEnabled READ glassEnabled WRITE setGlassEnabled NOTIFY glassEnabledChanged)
    Q_PROPERTY(bool expanded READ expanded NOTIFY expandedChanged)
    Q_PROPERTY(bool available READ available NOTIFY changed)
    Q_PROPERTY(uint windowRevision READ windowRevision NOTIFY changed)
public:
    WindowTitle() {
        // 1. 桌面和活动由 KDE 同步，保留独立窗口以区分同一应用的多个实例。
        connect(source.get(), &TaskSource::titleEnabledChanged, this, [this] {
            // 标题和玻璃均关闭后断开面板视图，其他屏幕和通知使用的任务源保持有效。
            tasks.setSourceModel((enabled() || glass) ? taskSource() : nullptr);
            update.start(0);
            emit settingsChanged();
        });
        if (enabled()) tasks.setSourceModel(taskSource());
        tasks.setFilterByScreen(true);
        tasks.setFilterByVirtualDesktop(true);
        // 每屏可处于不同虚拟桌面，焦点屏的全局桌面编号会错误排除另一屏的窗口。
        connect(&source->desktop, &TaskManager::VirtualDesktopInfo::currentDesktopForScreenChanged,
                this, &WindowTitle::syncDesktop);
        connect(&source->desktop, &TaskManager::VirtualDesktopInfo::currentDesktopChanged,
                this, &WindowTitle::syncDesktop);
        tasks.setFilterByActivity(true);
        tasks.setActivity(source->activity.currentActivity());
        connect(&source->activity, &TaskManager::ActivityInfo::currentActivityChanged, this, [this] {
            tasks.setActivity(source->activity.currentActivity());
        });

        // 2. 同一事件循环内的移屏、失焦和重排合并刷新，空闲时不轮询。
        update.setSingleShot(true);
        connect(&update, &QTimer::timeout, this, &WindowTitle::refresh);
        auto schedule = [this] { update.start(0); };
        connect(&tasks, &Tasks::dataChanged, this, &WindowTitle::tasksChanged);
        connect(&tasks, &Tasks::rowsInserted, this, schedule);
        connect(&tasks, &Tasks::rowsRemoved, this, schedule);
        connect(&tasks, &Tasks::rowsMoved, this, schedule);
        connect(&tasks, &Tasks::modelReset, this, schedule);
        connect(&tasks, &Tasks::layoutChanged, this, schedule);
    }

    ~WindowTitle() override {
        // KDE 模型析构时仍会发出删行信号，先断开回调，避免访问已析构的刷新定时器。
        disconnect(source.get(), nullptr, this, nullptr);
        disconnect(&tasks, nullptr, this, nullptr);
        disconnect(&source->desktop, nullptr, this, nullptr);
        disconnect(&source->activity, nullptr, this, nullptr);
        update.stop();
    }

    bool enabled() const { return source->titleEnabled(); }
    QAbstractItemModel *taskSource() const { return &source->windows; }
    QRect screenRect() const { return tasks.screenGeometry(); }
    void setScreenRect(QRect rect) {
        if (screenRect() == rect) return;
        tasks.setScreenGeometry(rect);
        syncDesktop();
        emit screenChanged();
        update.start(0);
    }
    QString caption() const { return text; }
    QVariant icon() const { return decoration; }
    bool available() const { return shown.isValid(); }
    bool expanded() const { return hasExpanded; }
    bool glassEnabled() const { return glass; }
    void setGlassEnabled(bool value) {
        if (glass == value) return;
        glass = value;
        if (!enabled()) {
            tasks.setSourceModel(glass ? taskSource() : nullptr);
            update.start(0);
        }
        emit glassEnabledChanged();
    }

    /**
     * 按分段玻璃的实际外框合并模糊遮罩，间隔保留透明。
     * @param sections 每段在面板中的逻辑矩形，含时钟当前展开宽度
     * @param radius 圆角半径上限，窄图标不超过自身短边的一半
     * @param offset Plasma 提交遮罩时会自动补回的浮动偏移
     * @return 本屏的有效圆角区域，没有有效分段时为空
     */
    Q_INVOKABLE QRegion glassMask(const QVariantList &sections, qreal radius, const QPointF &offset) const {
        QRegion mask;
        for (const auto &section : sections) {
            // 1. 抵消原生偏移，与 LiquidGlass 使用相同的逻辑半径。
            const auto box = section.toRectF().translated(-offset);
            if (box.isEmpty()) continue;
            const auto corner = qMin(radius, qMin(box.width(), box.height()) / 2);
            // 2. 仅合并实际着色的区域，托盘图标之间不产生连续的模糊条。
            QPainterPath path;
            path.addRoundedRect(box, corner, corner);
            mask += QRegion(path.toFillPolygon().toPolygon());
        }
        return mask;
    }
    uint windowRevision() const { return revision; }

    enum Gesture { Maximize, Close, Cycle, Lower, Expand, Restore };
    Q_ENUM(Gesture)

    /**
     * @param gesture 顶栏鼠标操作。若目标移屏、关闭或被替换，本次操作取消。
     */
    Q_INVOKABLE void trigger(Gesture gesture) {
        // 1. 重新核对用户看到的目标，禁止用已经失效的行号关闭其他窗口。
        const auto choice = selection();
        const auto index = tasks.index(choice.selected, 0);
        if (index != shown) return;
        if (gesture == Cycle) {
            if (choice.next >= 0) tasks.requestActivate(tasks.index(choice.next, 0));
            return;
        }
        if (!index.isValid()) return;

        // 2. 最大化和还原都使用 KDE 切换接口，仅在状态需要变化时发送。
        const bool maximized = index.data(Role::IsMaximized).toBool();
        switch (gesture) {
        case Close: tasks.requestClose(index); break;
        case Lower:
            if (maximized) tasks.requestToggleMaximized(index);
            else tasks.requestToggleMinimized(index);
            break;
        case Maximize: tasks.requestToggleMaximized(index); break;
        case Expand: if (!maximized) tasks.requestToggleMaximized(index); break;
        case Restore: if (maximized) tasks.requestToggleMaximized(index); break;
        case Cycle: break;
        }
    }

signals:
    void settingsChanged();
    void expandedChanged();
    void glassEnabledChanged();
    void changed();
    void screenChanged();

private:
    /**
     * 只合并可能改变本屏窗口选择或标题内容的更新。
     * @param first 变更范围的首行
     * @param last 变更范围的末行
     * @param roles 发生变化的属性，空列表表示整行可能已变
     */
    void tasksChanged(const QModelIndex &first, const QModelIndex &last, const QList<int> &roles) {
        // 1. 已排队的刷新将读取最新快照，不重复重启定时器。
        if (update.isActive()) return;
        if (roles.isEmpty()) {
            update.start(0);
            return;
        }

        // 2. 移屏和焦点变化需要重新选窗，其他窗口仅改标题或图标时跳过。
        for (int role : roles) {
            switch (role) {
            case Qt::DisplayRole:
            case Qt::DecorationRole:
            case Role::AppName:
                if (!shown.isValid() || shown.row() < first.row() || shown.row() > last.row()) continue;
                break;
            case Role::ScreenGeometry:
            case Role::Geometry:
            case Role::VirtualDesktops:
            case Role::Activities:
            case Role::IsWindow:
            case Role::SkipTaskbar:
            case Role::IsMinimized:
            case Role::IsFullScreen:
            case Role::IsMaximized:
            case Role::IsActive:
            case Role::LastActivated:
            case Role::StackingOrder:
                break;
            default:
                continue;
            }
            update.start(0);
            return;
        }
    }

    /** 仅按面板归属屏幕同步，切屏或切桌面时让 KDE 更新可用任务。 */
    void syncDesktop() {
        const auto current = source->desktop.currentDesktopByScreenGeometry(screenRect());
        if (tasks.virtualDesktop() != current) {
            tasks.setVirtualDesktop(current);
            update.start(0);
        }
    }

    /** @return Rust 根据本屏任务状态选出的标题行及滚轮切换行。 */
    panel_title::Selection selection() const {
        const QRect rect = screenRect();
        if ((!enabled() && !glass) || !rect.isValid() || tasks.virtualDesktop().toString().isEmpty()) return {-1, -1, false};
        std::vector<panel_title::Window> windows;
        windows.reserve(tasks.rowCount());
        for (int row = 0; row < tasks.rowCount(); ++row) {
            const auto idx = tasks.index(row, 0);
            // 另一屏只读归属，保留本屏原始行号供滚轮和关闭手势使用。
            if (idx.data(Role::ScreenGeometry).toRect() != rect) continue;
            const auto stamp = idx.data(Role::LastActivated).toDateTime();
            windows.push_back({row, true,
                idx.data(Role::IsWindow).toBool(), idx.data(Role::SkipTaskbar).toBool(),
                idx.data(Role::IsMinimized).toBool(), idx.data(Role::IsActive).toBool(),
                idx == lastUsed,
                stamp.isValid() ? stamp.toMSecsSinceEpoch() : 0, idx.data(Role::StackingOrder).toInt(),
                glass && (idx.data(Role::IsMaximized).toBool() || idx.data(Role::IsFullScreen).toBool())});
        }
        return panel_title::select({windows.data(), windows.size()});
    }

    /**
     * 同步本屏操作目标和显示内容，区分窗口切换和同一窗口内的标题更新。
     */
    void refresh() {
        // 1. 始终更新操作目标，两个窗口的标题与图标可能相同。
        const auto choice = selection();
        if (hasExpanded != choice.expanded) {
            hasExpanded = choice.expanded;
            emit expandedChanged();
        }
        const auto index = tasks.index(choice.selected, 0);
        const auto label = panel_title::caption(index.data(Role::AppName).toString().toStdString(),
                                                index.data(Qt::DisplayRole).toString().toStdString());
        // 只有本屏真正取得焦点的窗口能更新使用记录。临时置顶、模型重排和失焦不覆盖它。
        if (index.data(Role::IsActive).toBool()) lastUsed = index;
        if (lastUsed.isValid() && (lastUsed.data(Role::ScreenGeometry).toRect() != screenRect()
                || lastUsed.data(Role::IsMinimized).toBool())) {
            lastUsed = QPersistentModelIndex();
        }
        // 2. 窗口删除时持久索引已失效，用上次可用状态识别最后一个窗口关闭。
        const bool switched = shown != index || wasAvailable != index.isValid();
        shown = index;
        if (switched) ++revision;

        // 3. 在同一窗口内仅刷新真正变化的内容，避免进度和文件名更新反复触发切换。
        const auto caption = QString::fromUtf8(label.data(), label.size());
        const auto icon = index.data(Qt::DecorationRole);
        if (!switched && text == caption && decoration.metaType() == icon.metaType()) {
            if (icon.metaType() == QMetaType::fromType<QIcon>()) {
                if (decoration.value<QIcon>().cacheKey() == icon.value<QIcon>().cacheKey()) return;
            } else if (decoration == icon) {
                return;
            }
        }
        wasAvailable = available();
        text = caption;
        decoration = icon;
        emit changed();
    }

    /**
     * 先构造共享源，确保面板的过滤视图先于源模型析构。
     */
    std::shared_ptr<TaskSource> source = TaskSource::acquire();
    Tasks tasks;
    QTimer update;
    // 每个组件只记录自己的活动窗口，模型删行或桌面切换移除窗口时索引自动失效。
    QPersistentModelIndex lastUsed;
    QPersistentModelIndex shown;
    /**
     * 上次通知面板时是否有窗口，用于区分空标题与空屏。
     */
    bool wasAvailable = false;
    bool glass = false;
    bool hasExpanded = false;
    /**
     * 本屏当前窗口的切换序号，仅用于 QML 判断是否播放标题过渡。
     */
    uint revision = 0;
    QString text;
    QVariant decoration;
};

void registerWindowTitle(const char *uri) {
    qmlRegisterType<WindowTitle>(uri, 1, 0, "WindowTitle");
}
#include "WindowTitle.moc"
