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
