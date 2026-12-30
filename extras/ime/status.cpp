#include <fcitx/addonfactory.h>
#include <fcitx/addoninstance.h>
#include <fcitx/addonmanager.h>
#include <fcitx/inputcontext.h>
#include <fcitx/inputcontextmanager.h>
#include <fcitx/inputcontextproperty.h>
#include <fcitx/inputpanel.h>
#include <fcitx/instance.h>
#include <fcitx-module/dbus/dbus_public.h>
#include <fcitx-utils/event.h>
#include <fcitx-utils/key.h>
#include <fcitx-utils/standardpaths.h>

namespace {
using namespace fcitx;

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
            [this](Event &event) { dismiss(static_cast<InputContextEvent &>(event).inputContext()); });
        // 在旧版模块之前处理原始状态。旧版只认雾、abc、ABC，不会重复处理新标签。
        watcher_ = instance->watchEvent(EventType::InputContextUpdateUI, EventWatcherPhase::PreInputMethod,
            [this, instance](Event &event) {
                if (!enabled_) return;
                // 1. 仅处理 Rime 已生成的模式提示，不接收按键或读取输入内容。
                auto &update = static_cast<InputContextUpdateUIEvent &>(event);
                if (update.component() != UserInterfaceComponent::InputPanel) return;
                auto *ic = update.inputContext();
                auto &panel = ic->inputPanel();
                const auto &text = panel.overlayMessage();
                if (text.size() != 1 || !ic->hasFocus() || !panel.empty()
                    || (ic->capabilityFlags() & CapabilityFlag::PasswordOrSensitive)) return dismiss(ic);
                const auto &mode = text.stringAt(0);
                if (mode != "雾" && mode != "abc" && mode != "ABC") {
                    if (!text.formatAt(0).test(TextFormatFlag::DontCommit)) dismiss(ic);
                    return;
                }
                if (instance->inputMethod(ic) != "rime") return dismiss(ic);

                // 2. 使用输入法所在显示服务的锁定状态，优先显示大写锁定。
                auto mask = instance->xkbStateMask(ic->display());
                bool caps = mask && KeyStates(std::get<2>(*mask)).test(KeyState::CapsLock);
                uint32_t state = mode == "雾" ? 1 : 2;
                if (caps || mode == "ABC") state = 3;
                constexpr const char *labels[] = {"", "中", "EN", "A"};
                const std::string label = labels[state];
                panel.setOverlayMessage(Text(label, TextFormatFlag::DontCommit));
                owner_ = ic->watch();
                notify(state);

                // 3. 只清理本次短提示，后续的候选词和其他状态提示不受影响。
                auto *hint = ic->propertyFor(&hints_);
                hint->expiry = instance->eventLoop().addTimeEvent(
                    CLOCK_MONOTONIC, now(CLOCK_MONOTONIC) + 600000, 1000,
                    [weak = ic->watch(), label](EventSourceTime *, uint64_t) {
                        if (auto *ctx = weak.get()) {
                            auto &current = ctx->inputPanel();
                            const auto &message = current.overlayMessage();
                            if (message.size() == 1 && message.stringAt(0) == label
                                && message.formatAt(0).test(TextFormatFlag::DontCommit)) {
                                current.setOverlayMessage(Text());
                                ctx->updateUserInterface(UserInterfaceComponent::InputPanel);
                            }
                        }
                        return true;
                    });
                hint->expiry->setOneShot();
            });
    }
    // 移走模块配置后允许原进程立即停用，避免为了回退断开 KWin 的输入通道。
    void reloadConfig() override {
        enabled_ = !StandardPaths::global().locate(StandardPathsType::PkgData, "addon/enhancermodeseal.conf").empty();
        if (!enabled_) dismiss(owner_.get());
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
    /**
     * 仅当前显示提示的输入框可以撤销它。
     */
    TrackableObjectReference<InputContext> owner_;
    /**
     * 回退后停止处理新提示。
     */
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
