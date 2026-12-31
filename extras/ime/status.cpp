#include <fcitx/addonfactory.h>
#include <fcitx/addoninstance.h>
#include <fcitx/addonmanager.h>
#include <fcitx/candidatelist.h>
#include <fcitx/inputcontext.h>
#include <fcitx/inputcontextmanager.h>
#include <fcitx/inputcontextproperty.h>
#include <fcitx/inputpanel.h>
#include <fcitx/instance.h>
#include <fcitx-module/dbus/dbus_public.h>
#include <fcitx-utils/event.h>
#include <fcitx-utils/key.h>
#include <fcitx-utils/standardpaths.h>
#include <string>

namespace {
using namespace fcitx;

/**
 * 兼容雾凇、小鹤、白霜、原版 Rime 与常见拼音输入法的紧凑模式提示标签。
 */
int classifyMode(const std::string &label) {
    if (label == "雾" || label == "中" || label == "拼" || label == "汉"
        || label == "双" || label == "鹤" || label == "霜" || label == "五" || label == "仓") {
        return 1;
    }
    if (label == "abc" || label == "英" || label == "EN" || label == "En" || label == "A") {
        return 2;
    }
    if (label == "ABC") {
        return 3;
    }
    return 0;
}

bool supportedIm(const std::string &im) {
    return im == "rime" || im == "pinyin" || im == "shuangpin" || im == "wbx" || im == "wbpy";
}

/**
 * 热更新后同一进程内可能仍有旧模块。新提示单独计时，输入框销毁时自动取消。
 */
struct Hint : InputContextProperty {
    std::unique_ptr<EventSourceTime> expiry;
};

class StatusLabel final : public AddonInstance {
public:
    explicit StatusLabel(Instance *instance) : instance_(instance) {
        if (!instance->inputContextManager().registerProperty("enhancerModeSeal", &hints_)) return;
        focus_ = instance->watchEvent(EventType::InputContextFocusOut, EventWatcherPhase::Default,
            [this](Event &event) {
                dismiss(static_cast<InputContextEvent &>(event).inputContext());
                sendRow(-1, 0);
            });
        // 在旧版模块之前处理原始状态。同时发布候选行索引供嘿咻滚珠跨行弹性滑动。
        watcher_ = instance->watchEvent(EventType::InputContextUpdateUI, EventWatcherPhase::PreInputMethod,
            [this, instance](Event &event) {
                if (!enabled_) return;
                auto &update = static_cast<InputContextUpdateUIEvent &>(event);
                if (update.component() != UserInterfaceComponent::InputPanel) return;
                auto *ic = update.inputContext();
                auto &panel = ic->inputPanel();

                // 0. 发布当前高亮候选行索引，仅在 (row, total) 实际变化时发送信号。
                if (ic->hasFocus() && !(ic->capabilityFlags() & CapabilityFlag::PasswordOrSensitive)) {
                    if (auto list = panel.candidateList(); list && list->size() > 0) {
                        bool hasHeader = !panel.preedit().empty() || !panel.auxUp().empty();
                        int cursor = list->cursorIndex();
                        int row = cursor >= 0 ? (hasHeader ? cursor + 1 : cursor) : -1;
                        int total = (hasHeader ? 1 : 0) + list->size();
                        sendRow(row, total);
                    } else {
                        sendRow(-1, 0);
                    }
                } else {
                    sendRow(-1, 0);
                }

                // 1. 仅处理输入法已生成的模式提示，不接收按键或读取输入内容。
                const auto &text = panel.overlayMessage();
                if (text.size() != 1 || !ic->hasFocus() || !panel.empty()
                    || (ic->capabilityFlags() & CapabilityFlag::PasswordOrSensitive)) return dismiss(ic);
                const auto &mode = text.stringAt(0);
                int classified = classifyMode(mode);
                if (!classified) {
                    if (!text.formatAt(0).test(TextFormatFlag::DontCommit)) dismiss(ic);
                    return;
                }
                if (!supportedIm(instance->inputMethod(ic))) return dismiss(ic);

                // 2. 使用输入法所在显示服务的锁定状态，优先显示大写锁定。
                auto mask = instance->xkbStateMask(ic->display());
                bool caps = mask && KeyStates(std::get<2>(*mask)).test(KeyState::CapsLock);
                uint32_t state = static_cast<uint32_t>(classified);
                if (caps) state = 3;
                constexpr const char *labels[] = {"", "中", "EN", "A"};
                const std::string label = labels[state];
                // 先发出并 flush ModeHint，再提交面板文本，减少首帧与 Wayland 表面到达顺序竞态。
                owner_ = ic->watch();
                notify(state);
                panel.setOverlayMessage(Text(label, TextFormatFlag::DontCommit));

                // 3. 只清理本次短提示，后续的候选词和其他状态提示不受影响。
                //    自然到期先解除 owner_，避免在 Wayland 隐藏前抢先发出 ModeHint(0) 闪回原框。
                auto *hint = ic->propertyFor(&hints_);
                hint->expiry = instance->eventLoop().addTimeEvent(
                    CLOCK_MONOTONIC, now(CLOCK_MONOTONIC) + 600000, 1000,
                    [this, alive = alive_, weak = ic->watch(), label](EventSourceTime *, uint64_t) {
                        if (auto *ctx = weak.get()) {
                            auto &current = ctx->inputPanel();
                            const auto &message = current.overlayMessage();
                            if (message.size() == 1 && message.stringAt(0) == label
                                && message.formatAt(0).test(TextFormatFlag::DontCommit)) {
                                if (*alive && owner_.get() == ctx) owner_.unwatch();
                                current.setOverlayMessage(Text());
                                ctx->updateUserInterface(UserInterfaceComponent::InputPanel);
                            }
                        }
                        return true;
                    });
                hint->expiry->setOneShot();
            });
    }
    ~StatusLabel() override { *alive_ = false; }
    // 移走模块配置后允许原进程立即停用，避免为了回退断开 KWin 的输入通道。
    void reloadConfig() override {
        enabled_ = !StandardPaths::global().locate(StandardPathsType::PkgData, "addon/enhancermodeseal.conf").empty();
        if (!enabled_) {
            dismiss(owner_.get());
            sendRow(-1, 0);
        }
    }
private:
    /**
     * 只向当前会话的 KWin 发送模式，缺少总线时仍显示原生文字。
     * @param state 0 取消，1 中文，2 英文，3 大写锁定
     */
    void notify(uint32_t state) {
        auto *module = instance_->addonManager().addon("dbus");
        if (!module) return;
        auto *bus = module->call<IDBusModule::bus>();
        if (!bus) return;
        auto signal = bus->createSignal("/DesktopEnhancer", "org.desktopenhancer.Desktop.Optics", "ModeHint");
        if (!signal) return;
        signal.setDestination("org.kde.KWin");
        signal << state;
        signal.send();
        bus->flush();
    }

    /**
     * 发送当前候选高亮行位置与总行数（不含候选文字内容）。
     */
    void sendRow(int row, int total) {
        if (row == lastRow_ && total == lastTotal_) return;
        lastRow_ = row;
        lastTotal_ = total;
        auto *module = instance_->addonManager().addon("dbus");
        if (!module) return;
        auto *bus = module->call<IDBusModule::bus>();
        if (!bus) return;
        auto signal = bus->createSignal("/DesktopEnhancer", "org.desktopenhancer.Desktop.Optics", "CandidateRow");
        if (!signal) return;
        signal.setDestination("org.kde.KWin");
        signal << static_cast<int32_t>(row) << static_cast<int32_t>(total);
        signal.send();
    }

    /**
     * @param ic 失焦或开始输入的上下文，旧输入框的定时器不能撤销新提示
     */
    void dismiss(InputContext *ic) {
        if (!ic || owner_.get() != ic) return;
        owner_.unwatch();
        notify(0);
    }

    Instance *instance_;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
    TrackableObjectReference<InputContext> owner_;
    int lastRow_ = -1;
    int lastTotal_ = 0;
    bool enabled_ = true;
    SimpleInputContextPropertyFactory<Hint> hints_;
    std::unique_ptr<HandlerTableEntry<EventHandler>> focus_;
    std::unique_ptr<HandlerTableEntry<EventHandler>> watcher_;
};

class StatusFactory final : public AddonFactory {
public:
    AddonInstance *create(AddonManager *manager) override {
        return new StatusLabel(manager->instance());
    }
};
}
FCITX_ADDON_FACTORY_V2(enhancermodeseal, StatusFactory)
