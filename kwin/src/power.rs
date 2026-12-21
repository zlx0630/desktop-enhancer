//! 合成器只传入状态和持久配置，策略不直接访问窗口或总线。
use desktop_core::Settings;

#[cxx::bridge(namespace = "desktop_power")]
mod ffi {
    struct Policy {
        /// 插电且没有前台全屏窗口时允许的效果。
        effects: u8,
        /// 是否响应电池供电。
        battery: bool,
        /// 是否响应前台全屏。
        fullscreen: bool,
    }

    extern "Rust" {
        fn load_policy() -> Policy;
        fn active_mask(policy: &Policy, on_battery: bool, fullscreen: bool) -> u8;
    }
}

/// @return 按拖动、跨屏、焦点、壁纸的固定顺序编码当前设置。
fn load_policy() -> ffi::Policy {
    let s = Settings::load();
    ffi::Policy {
        effects: u8::from(s.draginset)
            | u8::from(s.screenpass) << 1
            | u8::from(s.softfocusrise) << 2
            | u8::from(s.wallfocus) << 3,
        battery: s.battery_saver,
        fullscreen: s.fullscreen_saver,
    }
}

/// @param policy 用户选择的动画及触发条件
/// @param on_battery 系统当前由电池供电
/// @param fullscreen 活动窗口处于全屏
/// @return 当前允许的装饰动画，任一节能条件成立时暂停，恢复后仍尊重逐项开关。
fn active_mask(policy: &ffi::Policy, on_battery: bool, fullscreen: bool) -> u8 {
    if (policy.battery && on_battery) || (policy.fullscreen && fullscreen) {
        0
    } else {
        policy.effects
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn overlapping_triggers_preserve_disabled_animations() {
        let mut p = ffi::Policy {
            effects: 0b1101,
            battery: true,
            fullscreen: true,
        };
        assert_eq!(active_mask(&p, false, false), 13);
        assert_eq!(active_mask(&p, true, true), 0);
        assert_eq!(active_mask(&p, true, false), 0);
        assert_eq!(active_mask(&p, false, true), 0);
        p.battery = false;
        assert_eq!(active_mask(&p, true, false), 13);
        assert_eq!(active_mask(&p, true, true), 0);
        p.fullscreen = false;
        assert_eq!(active_mask(&p, true, true), 13);
    }
}
