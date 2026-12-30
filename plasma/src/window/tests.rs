use super::*;

fn task(row: i32, time: i64) -> Window {
    Window {
        row,
        activated_ms: time,
        local: true,
        window: true,
        ..Default::default()
    }
}

#[test]
fn other_screen_focus_cannot_replace_caption() {
    let mut tasks = [task(0, 19), task(1, 12), task(2, 55)];
    tasks[2].active = true;
    tasks[2].local = false;
    assert_eq!(
        select(&tasks),
        Selection {
            selected: 0,
            next: 1,
            expanded: false,
        }
    );
    tasks[1].active = true;
    assert_eq!(select(&tasks).selected, 1);
}

#[test]
fn move_minimize_close_and_restore() {
    let mut tasks = [task(0, 12), task(1, 45)];
    tasks[1].minimized = true;
    assert_eq!(
        select(&tasks),
        Selection {
            selected: 0,
            next: 1,
            expanded: false,
        }
    );
    tasks[1].minimized = false;
    assert_eq!(
        select(&tasks),
        Selection {
            selected: 1,
            next: 0,
            expanded: false,
        }
    );
    tasks[1].local = false;
    assert_eq!(
        select(&tasks),
        Selection {
            selected: 0,
            next: -1,
            expanded: false,
        }
    );
    assert_eq!(
        select(&tasks[1..]),
        Selection {
            selected: -1,
            next: -1,
            expanded: false,
        }
    );
}

#[test]
fn empty_screen_has_no_target() {
    let mut tasks = [task(0, 1), task(1, 2), task(2, 3)];
    tasks[0].skip = true;
    tasks[1].window = false;
    tasks[2].minimized = true;
    assert_eq!(
        select(&tasks),
        Selection {
            selected: -1,
            next: 2,
            expanded: false,
        }
    );
    assert_eq!(
        select(&[]),
        Selection {
            selected: -1,
            next: -1,
            expanded: false,
        }
    );
}

#[test]
fn stacking_breaks_unknown_activation_ties() {
    let mut tasks = [task(0, 0), task(1, 0)];
    tasks[0].stack = 3;
    assert_eq!(select(&tasks).selected, 0);
    tasks[1].activated_ms = 10;
    assert_eq!(select(&tasks).selected, 1);
}

#[test]
fn preserve_utf8_and_remove_only_matching_names() {
    assert_eq!(
        caption("Dolphin", "下载 - 图片 — Dolphin"),
        "Dolphin - 下载 - 图片"
    );
    assert_eq!(caption("Kate", "Kate — 草稿"), "Kate — 草稿");
    assert_eq!(caption("", "设置"), "设置");
    assert_eq!(caption("Firefox", "Firefox"), "Firefox");
    assert_eq!(caption("Chrome", "Rust - 学习"), "Chrome - Rust - 学习");
}

#[test]
fn keep_used_window_when_focus_leaves_even_with_an_overlay() {
    let mut tasks = [task(0, 0), task(1, 200), task(2, 300)];
    tasks[0].last_used = true;
    tasks[1].stack = 100;
    tasks[2].active = true;
    tasks[2].local = false;
    assert_eq!(select(&tasks).selected, 0);
    tasks[1].active = true;
    assert_eq!(select(&tasks).selected, 1);
    tasks[1].active = false;
    tasks[0].minimized = true;
    assert_eq!(select(&tasks).selected, 1);
    tasks[0].minimized = false;
    tasks[0].local = false;
    assert_eq!(select(&tasks).selected, 1);
}

#[test]
fn glass_uses_only_visible_local_windows() {
    let mut windows = [task(0, 1), task(1, 2)];
    windows[1].active = true;
    windows[0].expanded = true;
    assert!(select(&windows).expanded);
    assert_eq!(select(&windows).selected, 1);
    windows[0].minimized = true;
    assert!(!select(&windows).expanded);
    windows[0].minimized = false;
    windows[0].local = false;
    assert!(!select(&windows).expanded);
    windows[0].local = true;
    windows[0].skip = true;
    assert!(!select(&windows).expanded);
}

#[test]
fn glass_mask_leaves_soft_edges_to_the_shader() {
    // 两屏的时钟、任务栏、圆形入口和窄段都要保留外框，遮罩不能覆盖半透明圆弧。
    for (w, h) in [(125, 30), (68, 30), (30, 30), (34, 34), (245, 34), (13, 34)] {
        let r = f64::from(w.min(h)) / 2.0;
        let rows = glass_insets(w, h, 17.0);
        assert_eq!(rows.len(), h as usize);
        assert_eq!(rows[h as usize / 2], 0);
        for (y, &x) in rows.iter().enumerate() {
            assert_eq!(x, rows[rows.len() - 1 - y]);
            assert!(x >= 0 && 2 * x < w);
            let dy = (r - (y.min(rows.len() - 1 - y) as f64 + 0.5)).max(0.0);
            let dx = r - (f64::from(x) + 0.5);
            assert!(dx.max(0.0).hypot(dy) <= r - 0.45 + 1e-9);
            assert!(x == 0 || (dx + 1.0).hypot(dy) > r - 0.45);
        }
    }
    assert!(glass_insets(0, 34, 17.0).is_empty());
    assert!(glass_insets(34, 81, 17.0).is_empty());
}
