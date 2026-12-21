use super::*;

#[test]
fn visible_text_only() {
    assert_eq!(
        plain("  你好<br />☕️  &lt;x&gt; \n <b>消息</b> "),
        "你好 ☕️ <x> 消息"
    );
    assert_eq!(plain("2 < 5"), "2 < 5");
    assert_eq!(plain("&amp;lt; &quot; &amp;"), "&lt; \" &");
}

#[test]
fn native_interaction_is_preserved() {
    let normal = ffi::Notice {
        message: true,
        critical: false,
        interactive: false,
        persistent: false,
        inhibited: false,
        has_text: true,
    };
    assert!(eligible(&normal));
    assert!(!eligible(&ffi::Notice {
        critical: true,
        ..normal
    }));
    assert!(!eligible(&ffi::Notice {
        interactive: true,
        ..normal
    }));
    assert!(!eligible(&ffi::Notice {
        persistent: true,
        ..normal
    }));
    assert!(!eligible(&ffi::Notice {
        message: false,
        ..normal
    }));
    assert!(!eligible(&ffi::Notice {
        has_text: false,
        ..normal
    }));
    assert!(!eligible(&ffi::Notice {
        inhibited: true,
        ..normal
    }));
}

#[test]
fn exact_id_wins_and_most_recent_breaks_ties() {
    let candidate = |row, id: &str, attention, active| ffi::Candidate {
        row,
        app_id: id.into(),
        app_name: "聊天".into(),
        attention,
        active,
        activated_ms: 0,
    };
    let mut tasks = [
        candidate(1, "other", true, true),
        candidate(4, "chat", false, true),
        candidate(7, "CHAT.desktop", true, false),
        candidate(8, "chat", true, false),
    ];
    assert_eq!(select_window(" Chat.desktop ", "聊天", &tasks), 7);
    assert_eq!(select_window("", "聊天", &tasks), 1);
    assert_eq!(select_window("chat-helper", "聊", &tasks), -1);
    assert_eq!(select_window("", "", &tasks), -1);
    assert_eq!(select_window("chat", "聊天", &[]), -1);

    // 共享源按虚拟桌面排列，优先使用激活时间而不是源行号。
    tasks[3].activated_ms = 30;
    assert_eq!(select_window("chat", "聊天", &tasks), 8);
    tasks[2].activated_ms = 50;
    assert_eq!(select_window("chat", "聊天", &tasks), 7);
}

#[test]
fn only_new_and_unread() {
    assert!(!unread(true, 200, 100));
    assert!(!unread(false, 100, 100));
    assert!(!unread(false, 99, 100));
    assert!(unread(false, 101, 100));
}

#[test]
fn same_notification_does_not_double_count() {
    assert_eq!(next_count(0, "", "app", false), 1);
    assert_eq!(next_count(2, "app", "app", true), 2);
    assert_eq!(next_count(2, "app", "app", false), 3);
    assert_eq!(next_count(2, "app", "other", false), 1);
}

#[test]
fn timing_boundaries() {
    assert_eq!(scroll_ms(0), 350);
    assert_eq!(scroll_ms(49), 1021);
    assert_eq!(display_ms(scroll_ms(0)), 8000);
    assert_eq!(display_ms(scroll_ms(480)), 12800);
    assert_eq!(display_ms(scroll_ms(i32::MAX)), 20000);
}
