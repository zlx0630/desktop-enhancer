//! 面板开关从同一份配置快照读取，避免窗口标题和灵动岛分别读取磁盘。
#[cxx::bridge(namespace = "desktop_panel")]
mod ffi {
    struct Options {
        /// 是否显示每屏独立标题。
        show_title: bool,
        /// 是否让主屏时钟接管普通通知。
        message_island: bool,
        /// 是否在顶栏标题胶囊底部显示后台下载/复制进度光丝。
        task_progress: bool,
    }
    extern "Rust" {
        fn options_path() -> String;
        fn load_options() -> Options;
    }
}

/// @return 当前用户的设置文件路径，配置目录未知时不添加文件监听。
fn options_path() -> String {
    desktop_core::Settings::path()
        .map(|path| path.to_string_lossy().into_owned())
        .unwrap_or_default()
}

/// @return 一次读取面板相关选项，配置缺失时保留原有显示行为。
fn load_options() -> ffi::Options {
    let settings = desktop_core::Settings::load();
    ffi::Options {
        show_title: settings.show_title,
        message_island: settings.message_island,
        task_progress: settings.task_progress,
    }
}
