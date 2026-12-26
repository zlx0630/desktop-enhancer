//! 屏幕边缘留白。GTK 仅负责显示器、透明表面、事件和计时器。
use desktop_core::Settings;
use std::ffi::{CStr, c_char, c_int, c_uint};
use std::process::ExitCode;

/// 各屏四边的预留量。每轮核对独立生成，不跨热插拔保存屏幕指针。
#[repr(C)]
#[derive(Clone, Copy)]
struct EdgePlan {
    /// 左、右、上、下的逻辑像素数，GTK 适配层在认领有效窗口后将对应项清零。
    px: [c_int; 4],
}

/// 根据已有面板留白计算独占区，避免把顶栏自身包含的空隙算两遍。
/// @param model GTK 报告的屏幕型号，未就绪时使用完整边距。
/// @param gap 统一配置提供的窗口边距，单位为逻辑像素。
/// @return 按 GtkLayerShellEdge 顺序排列的四边预留量。
fn layout(model: &[u8], gap: i32) -> EdgePlan {
    // 扣除顶栏玻璃下沿的透明区域，与 PanelGlass.qml 的 air（glassInset + 1）保持一致。
    let panel_air = match model {
        b"24576" | b"eDP-2" => 3,
        b"27B30H" | b"DP-1" => 2,
        _ => 0,
    };
    EdgePlan {
        px: [gap, gap, gap - panel_air, gap],
    }
}

/// 仅在同步回调内读取 GTK 型号，不保留借用的字符串。
/// @param model GLib 提供的空指针或以零结尾的有效型号。
/// @param gap 本次启动读取的统一配置值。
/// @return 当前屏幕的四边预留量。
unsafe extern "C" fn plan_edges(model: *const c_char, gap: c_int) -> EdgePlan {
    let model = if model.is_null() {
        &[][..]
    } else {
        // SAFETY: 适配层直接传入 gdk_monitor_get_model 的返回值，本次调用期间屏幕仍有强引用。
        unsafe { CStr::from_ptr(model) }.to_bytes()
    };
    layout(model, gap)
}

/// 缺边时按 1.5 秒起步的指数退避重试，成功或新事件接管时停止计时。
/// @param previous 上次重试间隔，单位毫秒，零表示尚未重试。
/// @param failed 本轮结束后是否仍需修复缺边。
/// @return 下一次延时毫秒数，零表示无需安排重试。
extern "C" fn retry_delay(previous: c_uint, failed: bool) -> c_uint {
    if !failed {
        return 0;
    }
    if previous == 0 {
        return 1_500;
    }
    previous.saturating_mul(2).min(30_000)
}

unsafe extern "C" {
    fn run_gtk_edges(
        gap: c_int,
        plan: unsafe extern "C" fn(*const c_char, c_int) -> EdgePlan,
        retry: extern "C" fn(c_uint, bool) -> c_uint,
    ) -> c_int;
}

fn main() -> ExitCode {
    let gap = Settings::load().gap;
    // SAFETY: GTK 在主线程运行。两个静态回调均无捕获，且不保留 GTK 对象或指针。
    let status = unsafe { run_gtk_edges(gap, plan_edges, retry_delay) };
    if status == 0 {
        ExitCode::SUCCESS
    } else {
        ExitCode::FAILURE
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn visible_margins_match_below_both_panels() {
        for model in [b"24576", b"eDP-2"] {
            assert_eq!(layout(model, 6).px, [6, 6, 3, 6]);
        }
        for model in [b"27B30H".as_slice(), b"DP-1"] {
            assert_eq!(layout(model, 6).px, [6, 6, 4, 6]);
        }
    }

    #[test]
    fn model_arrival_and_custom_gaps() {
        assert_eq!(layout(b"", 4).px, [4; 4]);
        assert_eq!(layout(b"24576", 4).px, [4, 4, 1, 4]);
        assert_eq!(layout(b"DP-1", 8).px, [8, 8, 6, 8]);
        assert_eq!(layout(b"Virtual-1", 8).px, [8; 4]);
    }

    #[test]
    fn failures_back_off_and_success_stops_polling() {
        let mut ms = 0;
        for expected in [1_500, 3_000, 6_000, 12_000, 24_000, 30_000, 30_000] {
            ms = retry_delay(ms, true);
            assert_eq!(ms, expected);
        }
        assert_eq!(retry_delay(ms, false), 0);
        assert_eq!(retry_delay(0, true), 1_500);
    }
}
