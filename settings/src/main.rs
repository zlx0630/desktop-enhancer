//! 面板与命令行共用同一条验证和应用路径。原生选项只读写 KWin 对应键。
use desktop_core::Settings;
use serde_json::Value;
use std::{
    env,
    fs::{self, File, OpenOptions},
    io::{self, Write},
    os::unix::fs::OpenOptionsExt,
    process::{Command, ExitCode},
    thread,
    time::Duration,
};

#[derive(Clone, Debug, PartialEq)]
struct Profile {
    /// 统一组件配置。
    options: Settings,
    /// KDE 活动窗口圆角与非活动窗口圆角，初值可不同。
    radius: u8,
    inactive: u8,
    /// KDE 背景模糊特效开关。
    blur: bool,
    /// 顶栏神灯开关，设置接口保留原有 magiclamp 字段。
    magiclamp: bool,
}

/// @param program 本地 KDE 或系统工具
/// @param args 不经 shell 解释的参数
/// @return 成功时返回去除首尾换行的输出，失败时附上出错的工具名。
fn run(program: &str, args: &[&str]) -> io::Result<String> {
    let out = Command::new(program).args(args).output()?;
    if !out.status.success() {
        return Err(io::Error::other(format!(
            "{} failed: {}",
            program,
            String::from_utf8_lossy(&out.stderr).trim()
        )));
    }
    Ok(String::from_utf8_lossy(&out.stdout).trim().to_owned())
}

/// @param group 配置分组
/// @param key KWin 选项
/// @param fallback 尚未显式设置时的默认值
/// @return 按目标类型校验后的值。
fn read_key<T: std::str::FromStr>(group: &str, key: &str, fallback: &str) -> io::Result<T> {
    run(
        "kreadconfig6",
        &[
            "--file",
            "kwinrc",
            "--group",
            group,
            "--key",
            key,
            "--default",
            fallback,
        ],
    )?
    .parse()
    .map_err(|_| io::Error::other(format!("Invalid KWin value for {key}")))
}

impl Profile {
    /// @return 从两个配置源读取当前状态，避免把设置页面的旧值覆盖到系统。
    fn read() -> io::Result<Self> {
        Ok(Self {
            options: Settings::read()?,
            radius: read_key("Round-Corners", "Size", "20")?,
            inactive: read_key("Round-Corners", "InactiveCornerRadius", "20")?,
            blur: read_key("Plugins", "blurEnabled", "true")?,
            magiclamp: read_key("Plugins", "panellampEnabled", "false")?,
        })
    }

    /// @return 面板接收的完整配置，原生配置与组件设置分开持久化。
    fn json(&self) -> Value {
        serde_json::json!({"options":self.options, "radius":self.radius,"inactive":self.inactive,
            "blur":self.blur,"magiclamp":self.magiclamp})
    }

    /// @param data 设置中心发出的完整表单
    /// @return 校验通过的配置，缺少字段、配置过期或间距越界时不写入。
    fn edited(&self, data: &Value) -> io::Result<Self> {
        // 1. 对照打开面板时的快照，拒绝覆盖其他窗口的新改动。
        if data["expected"] != self.json() {
            return Err(io::Error::other(
                "Settings changed. Reload before applying.",
            ));
        }
        let next = &data["next"];
        let mut options = Settings::parse(&serde_json::to_vec(&next["options"])?)?;
        if serde_json::to_value(&options)? != next["options"] {
            return Err(io::Error::other("Incomplete settings"));
        }
        options.previous_gap = if options.gap == self.options.gap {
            self.options.previous_gap
        } else {
            self.options.gap
        };
        // 2. 仅在用户调整半径时统一两个窗口状态。
        let radius = serde_json::from_value::<u8>(next["radius"].clone())?;
        if radius != self.radius && radius > 32 {
            return Err(io::Error::other("Corner radius exceeds 32 px"));
        }
        Ok(Self {
            options,
            radius,
            inactive: if radius == self.radius {
                self.inactive
            } else {
                radius
            },
            blur: serde_json::from_value(next["blur"].clone())?,
            magiclamp: serde_json::from_value(next["magiclamp"].clone())?,
        })
    }

    /// @param old 修改前的实际值
    /// @return 保存并刷新直接受影响的服务，失败时由调用方回退。
    fn apply(&self, old: &Self) -> io::Result<()> {
        // 1. 仅写改动过的原生键。原生动画和模糊保留 KDE 管理。
        let mut native_changed = false;
        for (group, key, before, after) in [
            (
                "Round-Corners",
                "Size",
                old.radius.to_string(),
                self.radius.to_string(),
            ),
            (
                "Round-Corners",
                "InactiveCornerRadius",
                old.inactive.to_string(),
                self.inactive.to_string(),
            ),
            (
                "Plugins",
                "blurEnabled",
                old.blur.to_string(),
                self.blur.to_string(),
            ),
        ] {
            if before != after {
                run(
                    "kwriteconfig6",
                    &["--file", "kwinrc", "--group", group, "--key", key, &after],
                )?;
                native_changed = true;
            }
        }
        if native_changed {
            run(
                "qdbus6",
                &["org.kde.KWin", "/KWin", "org.kde.KWin.reconfigure"],
            )?;
        }

        // 2. 面板监听原子替换。只有间距变化才需要重新申请屏幕边缘。
        if self.options != old.options {
            save(&self.options)?;
        }
        if self.options.gap != old.options.gap {
            run(
                "systemctl",
                &["--user", "restart", "plasma-window-gaps.service"],
            )?;
        }
        // 3. 面板开关独立生效，其余策略在新脚本实例中读取。
        let mut baseline = old.options.clone();
        baseline.show_title = self.options.show_title;
        baseline.message_island = self.options.message_island;
        if baseline != self.options || native_changed {
            reload_script()?;
        }
        // 4. 顶栏神灯独立加载。仅切换神灯时不重启布局脚本或面板。
        if self.magiclamp != old.magiclamp {
            apply_panel_lamp(self.magiclamp)?;
        }
        Ok(())
    }
}

/// 持久化统一神灯开关，并确认当前 KWin 会话使用相同的状态。
/// @param enabled 是否使用自定义神灯处理置前、最小化和还原
/// @return 加载状态不一致时报告错误，由表单应用流程回退。
fn apply_panel_lamp(enabled: bool) -> io::Result<()> {
    // 1. 沿用设置接口的 magiclamp 字段，磁盘只写自定义特效的启用键。
    run(
        "kwriteconfig6",
        &[
            "--file",
            "kwinrc",
            "--group",
            "Plugins",
            "--key",
            "panellampEnabled",
            "--type",
            "bool",
            if enabled { "true" } else { "false" },
        ],
    )?;

    // 2. KWin 重新读取配置后可能仍保留原来的脚本特效，按实际状态单独加载或卸载。
    let effect = |method: &str| {
        run(
            "qdbus6",
            &[
                "org.kde.KWin",
                "/Effects",
                &format!("org.kde.kwin.Effects.{method}"),
                "panellamp",
            ],
        )
    };
    let loaded = || {
        effect("isEffectLoaded")?
            .parse::<bool>()
            .map_err(|_| io::Error::other("Invalid Panel Lamp state"))
    };
    if loaded()? != enabled {
        effect(if enabled {
            "loadEffect"
        } else {
            "unloadEffect"
        })?;
        if loaded()? != enabled {
            return Err(io::Error::other("Panel Lamp state did not change"));
        }
    }
    Ok(())
}

/// @return 等待异步卸载结束再启动，避免新旧实例同时接管窗口。
fn reload_script() -> io::Result<()> {
    let script = "desktop-enhancer";
    let loaded = || {
        run(
            "qdbus6",
            &[
                "org.kde.KWin",
                "/Scripting",
                "org.kde.kwin.Scripting.isScriptLoaded",
                script,
            ],
        )
    };
    if loaded()? == "true" {
        run(
            "qdbus6",
            &[
                "org.kde.KWin",
                "/Scripting",
                "org.kde.kwin.Scripting.unloadScript",
                script,
            ],
        )?;
        for _ in 0..20 {
            if loaded()? == "false" {
                break;
            }
            thread::sleep(Duration::from_millis(40));
        }
        if loaded()? == "true" {
            return Err(io::Error::other("KWin script did not unload"));
        }
    }
    run(
        "qdbus6",
        &["org.kde.KWin", "/Scripting", "org.kde.kwin.Scripting.start"],
    )?;
    if loaded()? != "true" {
        return Err(io::Error::other("KWin script is not enabled"));
    }
    Ok(())
}

/// @param settings 已通过范围与类型校验的组件设置
/// @return 在目标目录内原子替换，避免文件监听者读到写了一半的内容。
fn save(settings: &Settings) -> io::Result<()> {
    let path = Settings::path()?;
    let tmp = path.with_extension(format!("json.{}.tmp", std::process::id()));
    let mut file = OpenOptions::new()
        .create_new(true)
        .write(true)
        .mode(0o600)
        .open(&tmp)?;
    let result = (|| {
        serde_json::to_writer_pretty(&mut file, settings)?;
        writeln!(file)?;
        file.sync_all()?;
        fs::rename(&tmp, &path)
    })();
    if result.is_err() {
        let _ = fs::remove_file(tmp);
    }
    result
}

/// @return 只在写入流程加锁。设置中心和安装器共享校验及配置路径。
fn execute() -> io::Result<()> {
    let action = env::args().nth(1).unwrap_or_else(|| "--read".into());
    match action.as_str() {
        "--read" => (),
        "--init" | "--apply" => {
            let path = Settings::path()?;
            fs::create_dir_all(
                path.parent()
                    .ok_or_else(|| io::Error::other("Invalid configuration directory"))?,
            )?;
            let lock = File::options()
                .write(true)
                .create(true)
                .truncate(false)
                .mode(0o600)
                .open(path.with_extension("lock"))?;
            lock.try_lock()
                .map_err(|_| io::Error::other("Settings are busy"))?;
            if action == "--init" {
                if !path.try_exists()? {
                    save(&Settings::default())?;
                }
            } else {
                let data: Value = serde_json::from_reader(io::stdin().lock())?;
                let before = Profile::read()?;
                let after = before.edited(&data)?;
                if let Err(cause) = after.apply(&before) {
                    if let Err(failure) = before.apply(&after) {
                        return Err(io::Error::other(format!(
                            "{cause}. Rollback failed: {failure}"
                        )));
                    }
                    return Err(cause);
                }
            }
        }
        _ => {
            return Err(io::Error::other(
                "Usage: desktop-enhancer [--read|--init|--apply]",
            ));
        }
    }
    println!("{}", Profile::read()?.json());
    Ok(())
}

fn main() -> ExitCode {
    match execute() {
        Ok(()) => ExitCode::SUCCESS,
        Err(e) => {
            eprintln!("{e}");
            ExitCode::FAILURE
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    fn original() -> Profile {
        Profile {
            options: Settings::default(),
            radius: 12,
            inactive: 10,
            blur: true,
            magiclamp: true,
        }
    }

    #[test]
    fn changes_preserve_external_preferences_and_previous_gap() {
        let p = original();
        let mut next = p.json();
        next["options"]["gap"] = 8.into();
        let after = p
            .edited(&serde_json::json!({"expected":p.json(),"next":next}))
            .unwrap();
        assert_eq!((after.options.gap, after.options.previous_gap), (8, 6));
        assert_eq!(after.inactive, 10);
        next["radius"] = 15.into();
        let changed = after
            .edited(&serde_json::json!({"expected":after.json(),"next":next}))
            .unwrap();
        assert_eq!((changed.radius, changed.inactive), (15, 15));
    }

    #[test]
    fn reject_stale_partial_and_invalid_edits() {
        let p = original();
        let mut change = serde_json::json!({"expected":{},"next":p.json()});
        assert!(p.edited(&change).is_err());
        change["expected"] = p.json();
        change["next"]["radius"] = 45.into();
        assert!(p.edited(&change).is_err());
        change["next"]["radius"] = 12.into();
        change["next"]["options"] = serde_json::json!({"gap":4});
        assert!(p.edited(&change).is_err());
    }
}
