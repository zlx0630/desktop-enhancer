#include <vector>
#include <QDateTime>
#include "TaskSource.h"
#include <qqml.h>
#include <abstracttasksmodel.h>
#include "desktop-plasma/src/notification/mod.rs.h"

using Roles = TaskManager::AbstractTasksModel;

// KDE 对象只在界面线程访问。CXX 传递值类型，Rust 不持有 Qt 模型或窗口指针。
class IslandCore : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool enabled READ enabled NOTIFY settingsChanged)
    Q_PROPERTY(QAbstractItemModel *taskSource READ taskSource CONSTANT)
public:
    IslandCore() {
        connect(source.get(), &TaskSource::islandEnabledChanged, this, &IslandCore::settingsChanged);
    }

    bool enabled() const { return source->islandEnabled(); }
    QAbstractItemModel *taskSource() const { return &source->windows; }

    /**
     * @param input 通知富文本
     * @return 可作为纯文本展示的 UTF-8 内容
     */
    Q_INVOKABLE QString plain(const QString &input) const {
        const auto text = island::plain(input.toStdString());
        return QString::fromUtf8(text.data(), text.size());
    }

    /**
     * @param model 跨屏且不分组的任务列表
     * @param entry 发送通知的应用标识
     * @param name 应用显示名
     * @return 匹配的模型行，未匹配时返回 -1
     */
    Q_INVOKABLE int windowRow(QAbstractItemModel *model, const QString &entry, const QString &name) const {
        if (!model) return -1;
        // 1. 只向 Rust 提供任务栏中真实窗口的匹配字段。
        std::vector<island::Candidate> windows;
        windows.reserve(model->rowCount());
        for (int row = 0; row < model->rowCount(); ++row) {
            const auto idx = model->index(row, 0);
            if (!idx.data(Roles::IsWindow).toBool() || idx.data(Roles::SkipTaskbar).toBool()) continue;
            const auto activated = idx.data(Roles::LastActivated).toDateTime();
            windows.push_back({row, rust::String(idx.data(Roles::AppId).toString().toStdString()),
                                rust::String(idx.data(Roles::AppName).toString().toStdString()),
                                idx.data(Roles::IsDemandingAttention).toBool(), idx.data(Roles::IsActive).toBool(),
                                activated.isValid() ? activated.toMSecsSinceEpoch() : 0});
        }
        // 2. 返回源模型行号，激活仍由原生任务模型处理。
        return island::select_window(entry.toStdString(), name.toStdString(), {windows.data(), windows.size()});
    }

    /**
     * @param flags 由原生通知提供的消息类别、交互和免打扰标志
     * @return 是否允许灵动岛接管
     */
    Q_INVOKABLE bool eligible(const QVariantMap &flags) const {
        return island::eligible({flags.value("message").toBool(), flags.value("critical").toBool(),
                                 flags.value("interactive").toBool(), flags.value("persistent").toBool(),
                                 flags.value("inhibited").toBool(), flags.value("hasText").toBool()});
    }

    /**
     * @param read 单条已读状态
     * @param timestamp 消息时间
     * @param cutoff 上次全部已读时间
     * @return 是否仍未读
     */
    Q_INVOKABLE bool unread(bool read, const QDateTime &timestamp, const QDateTime &cutoff) const {
        return timestamp.isValid() && island::unread(read, timestamp.toMSecsSinceEpoch(), cutoff.toMSecsSinceEpoch());
    }

    /**
     * @param count 当前预览条数
     * @param previous 前一应用
     * @param incoming 新应用
     * @param sameId 原消息是否被更新
     * @return 更新后的合并数量
     */
    Q_INVOKABLE int nextCount(int count, const QString &previous, const QString &incoming, bool sameId) const {
        return island::next_count(count, previous.toStdString(), incoming.toStdString(), sameId);
    }

    /** @param pixels 溢出像素数 @return 滚动毫秒数 */
    Q_INVOKABLE int scrollMs(int pixels) const { return island::scroll_ms(pixels); }
    /** @param duration 滚动毫秒数 @return 展示毫秒数 */
    Q_INVOKABLE int displayMs(int duration) const { return island::display_ms(duration); }
signals:
    void settingsChanged();

private:
    /**
     * 消息匹配与双屏标题复用同一任务源，保持跨屏和跨虚拟桌面访问。
     */
    std::shared_ptr<TaskSource> source = TaskSource::acquire();
};

void registerIslandCore(const char *uri) {
    qmlRegisterType<IslandCore>(uri, 1, 0, "IslandCore");
}
#include "IslandCore.moc"
