#include <fcitx/addonfactory.h>
#include <fcitx/addoninstance.h>
#include <fcitx/addonmanager.h>
#include <fcitx/inputcontext.h>
#include <fcitx/inputcontextmanager.h>
#include <fcitx/inputcontextproperty.h>
#include <fcitx/inputpanel.h>
#include <fcitx/instance.h>
#include <fcitx-utils/event.h>
#include <fcitx-utils/key.h>

namespace {
using namespace fcitx;

// 每个输入框独立管理提示，销毁输入框时会自动取消计时。
struct Hint : InputContextProperty {
    std::unique_ptr<EventSourceTime> expiry;
};

class StatusLabel final : public AddonInstance {
public:
    explicit StatusLabel(Instance *instance) {
        if (!instance->inputContextManager().registerProperty("zlxModeHint", &hints_)) return;
        watcher_ = instance->watchEvent(EventType::InputContextUpdateUI, EventWatcherPhase::Default,
            [this, instance](Event &event) {
                // 1. 仅处理 Rime 已生成的模式提示，不接收按键或读取输入内容。
                auto &update = static_cast<InputContextUpdateUIEvent &>(event);
                if (update.component() != UserInterfaceComponent::InputPanel) return;
                auto *ic = update.inputContext();
                auto &panel = ic->inputPanel();
                const auto &text = panel.overlayMessage();
                if (text.size() != 1 || !ic->hasFocus() || !panel.empty()
                    || (ic->capabilityFlags() & CapabilityFlag::PasswordOrSensitive)) return;
                const auto &mode = text.stringAt(0);
                if (mode != "雾" && mode != "abc" && mode != "ABC") return;
                if (instance->inputMethod(ic) != "rime") return;

                // 2. 使用输入法所在显示服务的锁定状态，优先显示大写锁定。
                auto mask = instance->xkbStateMask(ic->display());
                bool caps = mask && KeyStates(std::get<2>(*mask)).test(KeyState::CapsLock);
                std::string label = caps || mode == "ABC" ? "⇧ ABC" : mode == "雾" ? "中" : "EN";
                panel.setOverlayMessage(Text(label));

                // 3. 只清理本次短提示，后续的候选词和其他状态提示不受影响。
                auto *hint = ic->propertyFor(&hints_);
                hint->expiry = instance->eventLoop().addTimeEvent(
                    CLOCK_MONOTONIC, now(CLOCK_MONOTONIC) + 600000, 0,
                    [weak = ic->watch(), label](EventSourceTime *, uint64_t) {
                        if (auto *ctx = weak.get()) {
                            auto &current = ctx->inputPanel();
                            const auto &message = current.overlayMessage();
                            if (message.size() == 1 && message.stringAt(0) == label) {
                                current.setOverlayMessage(Text());
                                ctx->updateUserInterface(UserInterfaceComponent::InputPanel);
                            }
                        }
                        return true;
                    });
                hint->expiry->setOneShot();
            });
    }
private:
    SimpleInputContextPropertyFactory<Hint> hints_;
    std::unique_ptr<HandlerTableEntry<EventHandler>> watcher_;
};

class StatusFactory final : public AddonFactory {
public:
    AddonInstance *create(AddonManager *manager) override {
        return new StatusLabel(manager->instance());
    }
};
}
FCITX_ADDON_FACTORY_V2(zlxmodehint, StatusFactory)
