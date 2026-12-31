//! 桌面组件共享同一份用户配置。读取失败时保持原来的桌面行为。
use serde::{Deserialize, Serialize};
use std::{env, fs, io, path::PathBuf};

/// 屏幕尺寸以逻辑像素表示。每个选项只控制本项目负责的功能。
#[derive(Clone, Debug, PartialEq, Eq, Serialize, Deserialize)]
#[serde(default, deny_unknown_fields)]
pub struct Settings {
    /// 四边和分屏间距，范围 4 到 8 像素。
    pub gap: i32,
    /// 上次应用的间距，避免覆盖手动设定的其他分区。
    pub previous_gap: i32,
    /// 为原生平铺分区添加间隔和提示条。
    pub tiling: bool,
    /// 快捷键移屏后让鼠标跟随。
    pub follow_pointer: bool,
    /// 被其他窗口遮挡时抬高刚移屏的活动窗口。
    pub raise_on_move: bool,
    /// 校正接近铺满工作区却越过边距的窗口。
    pub fit_margins: bool,
    /// 启用每屏独立的窗口标题。
    pub show_title: bool,
    /// 用主屏时钟展示普通消息。
    pub message_island: bool,
    /// 电池供电时暂停装饰动画。
    pub battery_saver: bool,
    /// 前台全屏时暂停装饰动画。
    pub fullscreen_saver: bool,
    /// 首个窗口打开和最后一个窗口关闭时的壁纸景深。
    pub wallfocus: bool,
    /// 跨屏窗口过渡。
    pub screenpass: bool,
    /// 活动窗口提亮。
    pub softfocusrise: bool,
    /// 拖动时微缩并沿移动方向轻微倾斜。
    pub draginset: bool,
    /// 拖动平铺接缝调整窗口时显示实时比例胶囊。
    pub split_pill: bool,
    /// 顶栏标题胶囊底部显示后台下载/复制进度光丝。
    pub task_progress: bool,
    /// 虚拟桌面边界弹性光晕与电源插拔底边脉冲。
    pub edge_glow: bool,
}

impl Default for Settings {
    fn default() -> Self {
        Self {
            gap: 6,
            previous_gap: 6,
            tiling: true,
            follow_pointer: true,
            raise_on_move: true,
            fit_margins: true,
            show_title: true,
            message_island: true,
            battery_saver: true,
            fullscreen_saver: true,
            wallfocus: true,
            screenpass: true,
            softfocusrise: true,
            draginset: true,
            split_pill: true,
            task_progress: true,
            edge_glow: true,
        }
    }
}

impl Settings {
    /// @return 当前用户的配置路径，优先使用绝对的 XDG 配置目录。
    pub fn path() -> io::Result<PathBuf> {
        env::var_os("XDG_CONFIG_HOME")
            .map(PathBuf::from)
            .filter(|p| p.is_absolute())
            .or_else(|| env::var_os("HOME").map(|h| PathBuf::from(h).join(".config")))
            .map(|dir| dir.join("desktop-enhancer.json"))
            .ok_or_else(|| {
                io::Error::new(io::ErrorKind::NotFound, "Missing configuration directory")
            })
    }
    /// @param data 配置文件内容
    /// @return 验证后的设置，非法值交给设置中心提示。
    pub fn parse(data: &[u8]) -> io::Result<Self> {
        let settings: Self = serde_json::from_slice(data)?;
        if !(4..=8).contains(&settings.gap) || !(4..=8).contains(&settings.previous_gap) {
            return Err(io::Error::new(
                io::ErrorKind::InvalidData,
                "Gap must be between 4 and 8",
            ));
        }
        Ok(settings)
    }
    /// @return 首次运行使用默认值，已有配置的读取错误传回调用方。
    pub fn read() -> io::Result<Self> {
        match fs::read(Self::path()?) {
            Ok(bytes) => Self::parse(&bytes),
            Err(e) if e.kind() == io::ErrorKind::NotFound => Ok(Self::default()),
            Err(e) => Err(e),
        }
    }
    /// @return 插件加载时使用的设置，用户配置异常时采用安全默认值。
    pub fn load() -> Self {
        Self::read().unwrap_or_default()
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn missing_options_keep_original_desktop() {
        let s = Settings::parse(br#"{"gap":8,"show_title":false}"#).unwrap();
        assert_eq!(s.gap, 8);
        assert!(!s.show_title);
        assert!(s.message_island && s.follow_pointer && s.tiling);
        assert_eq!(s.previous_gap, 6);
    }

    #[test]
    fn reject_bad_configuration_without_overwriting_it() {
        for input in [
            r#"{"gap":3}"#,
            r#"{"gap":9}"#,
            r#"{"previous_gap":-1}"#,
            r#"{"typo":true}"#,
            r#"{"tiling":"true"}"#,
        ] {
            assert!(Settings::parse(input.as_bytes()).is_err());
        }
    }
}
