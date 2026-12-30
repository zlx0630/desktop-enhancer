//! 每次只使用 KDE 当前桌面与活动的窗口快照，不保存窗口标题或跨进程句柄。
#[cxx::bridge(namespace = "panel_title")]
mod ffi {
    /// KDE 任务行，用原始行号将操作交还给同一个模型。
    #[derive(Clone, Copy, Default)]
    struct Window {
        row: i32,
        local: bool,
        window: bool,
        skip: bool,
        minimized: bool,
        active: bool,
        /// 本屏上次实际取得焦点且仍有效的窗口，排在置顶和时间戳之前。
        last_used: bool,
        /// 最近激活的毫秒时间戳，零表示当前会话还没有记录。
        activated_ms: i64,
        stack: i32,
        /// 最大化或全屏。用于本屏顶栏的背景对比度。
        expanded: bool,
    }

    /// selected 为标题对应行，next 为向上滚动时的下一行。-1 表示无目标。
    #[derive(Debug, PartialEq)]
    struct Selection {
        selected: i32,
        next: i32,
        /// 任一可见窗口铺满本屏时为真，浮动对话框不影响底色。
        expanded: bool,
    }

    extern "Rust" {
        fn glass_insets(width: i32, height: i32, radius: f64) -> Vec<i32>;
        fn select(windows: &[Window]) -> Selection;
        fn caption(app: &str, title: &str) -> String;
    }
}

use ffi::{Selection, Window};

/// 仅在顶栏布局变化时计算一次。把圆角的半透明边缘留给合成器，避免整数遮罩越过玻璃。
/// @param width 胶囊宽度，单位为逻辑像素
/// @param height 胶囊高度，单位为逻辑像素
/// @param radius 面板允许的最大圆角半径
/// @return 每行左右对称的内缩量。尺寸无效或超出顶栏高度限制时返回空数组。
fn glass_insets(width: i32, height: i32, radius: f64) -> Vec<i32> {
    if width <= 0 || !(1..=80).contains(&height) || !radius.is_finite() {
        return Vec::new();
    }
    // 1. 圆弧内收略小于半像素，偶数直径的圆形按钮在四个切点仍保留原始外框。
    let r = radius.clamp(0.0, f64::from(width.min(height)) / 2.0);
    let inner = (r - 0.45).max(0.0);
    // 2. 以像素中心判断是否落在圆内，上下两半共用同一距离，避免多边形取整导致偏斜。
    (0..height)
        .map(|y| {
            let dy = (r - f64::from(y.min(height - 1 - y)) - 0.5).max(0.0);
            let span = (inner * inner - dy * dy).max(0.0).sqrt();
            ((r - span - 0.5).ceil() as i32).clamp(0, (width - 1) / 2)
        })
        .collect()
}

/// @param windows 当前桌面的未分组任务
/// @return 本屏可见窗口及本屏滚轮切换目标
fn select(windows: &[Window]) -> Selection {
    // 1. 只让本屏真实窗口参与。另一屏的全局焦点不能挤掉本屏标题。
    let local = windows.iter().filter(|w| w.local && w.window && !w.skip);
    let expanded = local.clone().any(|w| !w.minimized && w.expanded);
    let selected = local
        .clone()
        .filter(|w| !w.minimized)
        .max_by_key(|w| (w.active, w.last_used, w.activated_ms, w.stack))
        .map_or(-1, |w| w.row);

    // 2. 按面板任务顺序循环。允许滚轮恢复已最小化的本屏窗口。
    let next = local
        .filter(|w| w.row != selected)
        .min_by_key(|w| (w.row < selected, w.row))
        .map_or(-1, |w| w.row);
    Selection {
        selected,
        next,
        expanded,
    }
}

/// @param app 桌面应用名
/// @param title 窗口原始标题
/// @return 普通文本。仅在首尾应用名明确匹配时去重，保留文件名内的分隔符。
fn caption(app: &str, title: &str) -> String {
    let app = app.trim();
    let title = title.trim();
    if app.is_empty() {
        return title.to_owned();
    }
    if title.is_empty() || title.eq_ignore_ascii_case(app) {
        return app.to_owned();
    }

    // 1. 已带应用名前缀的标题照原样显示。
    for sep in [" — ", " – ", " - ", " -- ", " | "] {
        if let Some((head, _)) = title.split_once(sep)
            && head.eq_ignore_ascii_case(app)
        {
            return title.to_owned();
        }
    }
    // 2. 将应用名移到开头，避免文件名和应用名各显示两次。
    let mut content = title;
    for sep in [" — ", " – ", " - ", " -- ", " | "] {
        if let Some((head, tail)) = title.rsplit_once(sep)
            && tail.eq_ignore_ascii_case(app)
        {
            content = head;
            break;
        }
    }
    format!("{app} - {content}")
}

#[cfg(test)]
mod tests;
