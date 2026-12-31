//! KWin 只提供当前帧的几何与状态快照，Rust 不持有任何窗口句柄。
#[cxx::bridge(namespace = "enhancer_kwin")]
mod ffi {
    /// 脚本加载时读取一次配置，所有窗口使用同一份规则。
    struct Options {
        gap: i32,
        previous_gap: i32,
        tiling: bool,
        follow_pointer: bool,
        raise_on_move: bool,
        fit_margins: bool,
        split_pill: bool,
    }
    /// 逻辑像素坐标，允许负值与分数缩放。
    #[derive(Clone, Copy, Default, Debug, PartialEq)]
    struct Rect {
        x: f64,
        y: f64,
        width: f64,
        height: f64,
    }
    /// 当前虚拟桌面上的窗口，未平铺的窗口也可能遮住分隔线。
    #[derive(Clone, Copy)]
    struct Frame {
        area: Rect,
        output: i32,
        tiled: bool,
    }
    /// 分隔线中心、方向和可交互区间。
    #[derive(Clone, Copy, Debug, PartialEq)]
    struct Seam {
        x: f64,
        y: f64,
        vertical: bool,
        start: f64,
        end: f64,
    }
    extern "Rust" {
        fn options() -> Options;
        fn padding(opts: &Options, current: f64) -> f64;
        fn fit(frame: Rect, area: Rect, min_width: f64, min_height: f64) -> Rect;
        fn overlaps(frame: Rect, above: Rect) -> bool;
        fn lines(stack: &[Frame], gap: i32) -> Vec<Seam>;
        fn hit(seams: &[Seam], x: f64, y: f64) -> i32;
        fn bridge_desktops(
            screen_count: i32,
            maximized: bool,
            desktop_count: i32,
            different: bool,
            assigned_to_target: bool,
        ) -> bool;
    }
}

use ffi::{Frame, Options, Rect, Seam};
mod ime;
mod power;

/// @return 应用于当前脚本实例的设置。
fn options() -> Options {
    let s = desktop_core::Settings::load();
    Options {
        gap: s.gap,
        previous_gap: s.previous_gap,
        tiling: s.tiling,
        follow_pointer: s.follow_pointer,
        raise_on_move: s.raise_on_move,
        fit_margins: s.fit_margins,
        split_pill: s.split_pill,
    }
}

/// 只替换快速分屏与自定义分区的默认值、旧脚本的 6 像素及设置中心上次保存的间距。
/// @param opts 本次设置
/// @param current 根分区当前间距
/// @return 应保留或更新的间距，单位为逻辑像素。
fn padding(opts: &Options, current: f64) -> f64 {
    if opts.tiling && [0.0, 4.0, 6.0, f64::from(opts.previous_gap)].contains(&current) {
        f64::from(opts.gap)
    } else {
        current
    }
}

/// 只纠正近似铺满、越过工作区边缘的自由窗口。
/// @param frame 当前窗口外框
/// @param area 已扣除面板和留白的本屏工作区
/// @param min_width 应用最小宽度
/// @param min_height 应用最小高度
/// @return 无需调整时返回空矩形。
fn fit(frame: Rect, area: Rect, min_width: f64, min_height: f64) -> Rect {
    // 1. 四边需同时接近工作区，排除小窗口和横跨双屏的窗口。
    let left = frame.x - area.x;
    let top = frame.y - area.y;
    let edges = [
        left,
        top,
        area.width - frame.width - left,
        area.height - frame.height - top,
    ];
    if !edges.iter().all(|d| d.abs() <= 32.0) || edges.iter().all(|d| *d >= 0.0) {
        return Rect::default();
    }

    // 2. 优先平移，尺寸确实过大时才收缩至工作区，不突破应用限制。
    let width = frame.width.min(area.width);
    let height = frame.height.min(area.height);
    if width <= 0.0 || height <= 0.0 || width < min_width || height < min_height {
        return Rect::default();
    }
    Rect {
        x: frame.x.min(area.x + area.width - width).max(area.x),
        y: frame.y.min(area.y + area.height - height).max(area.y),
        width,
        height,
    }
}

/// @param frame 移屏后的窗口
/// @param above 同屏同桌面上层窗口
/// @return 仅接触边界时不算遮挡。
fn overlaps(frame: Rect, above: Rect) -> bool {
    above.x < frame.x + frame.width
        && above.y < frame.y + frame.height
        && frame.x < above.x + above.width
        && frame.y < above.y + above.height
}

/// @param a 左侧或上侧窗口
/// @param b 右侧或下侧窗口
/// @param vertical 是否检测竖直缝隙
/// @param gap 期望的分区间距
/// @return 允许 2 像素的缩放舍入误差，短边重叠不足 96 像素时不显示。
fn between(a: Rect, b: Rect, vertical: bool, gap: f64) -> Option<Seam> {
    let (near, far, start, end) = if vertical {
        (
            a.x + a.width,
            b.x,
            a.y.max(b.y),
            (a.y + a.height).min(b.y + b.height),
        )
    } else {
        (
            a.y + a.height,
            b.y,
            a.x.max(b.x),
            (a.x + a.width).min(b.x + b.width),
        )
    };
    if far <= near || (far - near - gap).abs() > 2.0 || end - start < 96.0 {
        return None;
    }
    let mid = ((near + far) / 2.0).round();
    let along = ((start + end) / 2.0).round();
    let (x, y) = if vertical { (mid, along) } else { (along, mid) };
    Some(Seam {
        x,
        y,
        vertical,
        start,
        end,
    })
}

/// @param stack 从低到高的可见窗口快照
/// @param gap 用户设置的分区间距
/// @return 同屏且中心未被覆盖的分隔线。
fn lines(stack: &[Frame], gap: i32) -> Vec<Seam> {
    let mut result = Vec::new();
    if gap <= 0 {
        return result;
    }
    for (i, lower) in stack.iter().enumerate().filter(|(_, w)| w.tiled) {
        let higher = &stack[i + 1..];
        for upper in higher
            .iter()
            .filter(|w| w.tiled && w.output == lower.output)
        {
            // 1. 窗口层级和空间顺序独立，水平与垂直均须检查两个方向。
            let a = lower.area;
            let b = upper.area;
            let Some(s) = [(a, b, true), (b, a, true), (a, b, false), (b, a, false)]
                .into_iter()
                .find_map(|(a, b, v)| between(a, b, v, f64::from(gap)))
            else {
                continue;
            };

            // 2. 普通浮动窗口遮住分隔线中心时，避免提示条穿透到上层。
            if !higher.iter().any(|w| {
                let r = w.area;
                w.output == lower.output
                    && s.x >= r.x
                    && s.x < r.x + r.width
                    && s.y >= r.y
                    && s.y < r.y + r.height
            }) {
                result.push(s);
            }
        }
    }
    result
}

/// @param seams 最近一次布局生成的分隔线
/// @param x 指针横坐标
/// @param y 指针纵坐标
/// @return 命中的索引，-1 表示不显示提示条。
fn hit(seams: &[Seam], x: f64, y: f64) -> i32 {
    seams
        .iter()
        .position(|s| {
            let (delta, along) = if s.vertical {
                (x - s.x, y)
            } else {
                (y - s.y, x)
            };
            delta.abs() <= 10.0 && along >= s.start + 8.0 && along <= s.end - 8.0
        })
        .map_or(-1, |i| i as i32)
}

/// 在最大化窗口桌面归属先于移屏变化时，短暂保留源桌面。
/// @param screen_count 当前输出数量
/// @param maximized 两个方向均最大化
/// @param desktop_count 当前所属桌面数，所有桌面时为零
/// @param different 两个输出是否使用不同桌面
/// @param assigned_to_target 窗口已归属目标桌面
/// @return 只有单一目标明确且不会覆盖用户多桌面配置时才介入。
fn bridge_desktops(
    screen_count: i32,
    maximized: bool,
    desktop_count: i32,
    different: bool,
    assigned_to_target: bool,
) -> bool {
    screen_count == 2 && maximized && desktop_count == 1 && different && assigned_to_target
}

#[cfg(test)]
mod tests;
