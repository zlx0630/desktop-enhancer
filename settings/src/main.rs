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

#[derive(Clone, Debug, PartialEq, Eq)]
struct SystemStatus {
    /// KDE 当前电源档位，仅用于展示，不参与保存冲突检查。
    power_profile: String,
    /// legion-power-profiles 服务活跃状态。
    legion_service: String,
}

impl SystemStatus {
    /// @return 读取系统电源状态，工具缺失或服务未安装时返回空/未运行状态。
    fn read() -> Self {
        Self {
            power_profile: run("powerprofilesctl", &["get"]).unwrap_or_default(),
            legion_service: run("systemctl", &["is-active", "legion-power-profiles.service"])
                .unwrap_or_else(|_| "inactive".into()),
        }
    }
}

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
    /// 液态玻璃实时折射与自适应字色特效开关。
    optics: bool,
    /// 分屏拼接圆角特效开关。
    tilecorners: bool,
    /// 窗口从顶栏图标展开/关闭动画开关。
    appflow: bool,
    /// 最大化、还原和快捷键分屏平滑变形开关。
    tileglide: bool,
    /// 虚拟桌面切换液态圆点指示器开关。
    desktopdots: bool,
    /// 剪贴板图片浮窗监听服务开关。
    pinshot_watch: bool,
    /// 只读系统状态，不参与乐观锁比对。
    system: SystemStatus,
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
            optics: read_key("Plugins", "enhancer_opticsEnabled", "false")?,
            tilecorners: read_key("Plugins", "kwin4_effect_tilecornersEnabled", "false")?,
            appflow: read_key("Plugins", "appflowEnabled", "false")?,
            tileglide: read_key("Plugins", "tileglideEnabled", "false")?,
            desktopdots: read_key("Plugins", "desktopdotsEnabled", "false")?,
            pinshot_watch: run("systemctl", &["--user", "is-active", "pinshot-watch.service"])
                .map(|s| s == "active")
                .unwrap_or(false),
            system: SystemStatus::read(),
        })
    }

    /// @return 仅包含可编辑字段的 JSON，用于提交前后的快照比对。
    fn editable_json(&self) -> Value {
        serde_json::json!({
            "options": self.options,
            "radius": self.radius,
            "inactive": self.inactive,
            "blur": self.blur,
            "magiclamp": self.magiclamp,
            "optics": self.optics,
            "tilecorners": self.tilecorners,
            "appflow": self.appflow,
            "tileglide": self.tileglide,
            "desktopdots": self.desktopdots,
            "pinshot_watch": self.pinshot_watch
        })
    }

    /// @return 面板接收的完整配置，包含只读的系统状态。
    fn json(&self) -> Value {
        let mut value = self.editable_json();
        value["system"] = serde_json::json!({
            "power_profile": self.system.power_profile,
            "legion_service": self.system.legion_service,
        });
        value
    }

    /// @param data 设置中心发出的完整表单
    /// @return 校验通过的配置，缺少字段、配置过期或间距越界时不写入。
    fn edited(&self, data: &Value) -> io::Result<Self> {
        // 1. 对照打开面板时的可编辑快照，忽略只读系统状态变化（例如 Fn+Q 切档）。
        let mut expected = data["expected"].clone();
        if let Some(map) = expected.as_object_mut() {
            map.remove("system");
        }
        if expected != self.editable_json() {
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
            optics: serde_json::from_value(next["optics"].clone())?,
            tilecorners: serde_json::from_value(next["tilecorners"].clone())?,
            appflow: serde_json::from_value(next["appflow"].clone())?,
            tileglide: serde_json::from_value(next["tileglide"].clone())?,
            desktopdots: serde_json::from_value(next["desktopdots"].clone())?,
            pinshot_watch: serde_json::from_value(next["pinshot_watch"].clone())?,
            system: self.system.clone(),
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
        baseline.task_progress = self.options.task_progress;
        baseline.edge_glow = self.options.edge_glow;
        if baseline != self.options || native_changed {
            reload_script()?;
        }
        // 4. 独立 KWin 特效按差异加载或卸载，互斥特效在启用时先关闭。
        if self.magiclamp != old.magiclamp {
            apply_kwin_effect("panellampEnabled", "panellamp", self.magiclamp)?;
        }
        if self.optics != old.optics {
            if self.optics {
                run(
                    "kwriteconfig6",
                    &[
                        "--file",
                        "kwinrc",
                        "--group",
                        "Plugins",
                        "--key",
                        "enhancer-opticsEnabled",
                        "--type",
                        "bool",
                        "true",
                    ],
                )?;
            }
            apply_kwin_effect("enhancer_opticsEnabled", "enhancer_optics", self.optics)?;
        }
        if self.tilecorners != old.tilecorners {
            if self.tilecorners {
                apply_kwin_effect(
                    "kwin4_effect_shapecornersEnabled",
                    "kwin4_effect_shapecorners",
                    false,
                )?;
            }
            apply_kwin_effect(
                "kwin4_effect_tilecornersEnabled",
                "kwin4_effect_tilecorners",
                self.tilecorners,
            )?;
        }
        if self.appflow != old.appflow {
            if self.appflow {
                apply_kwin_effect("scaleEnabled", "scale", false)?;
            }
            apply_kwin_effect("appflowEnabled", "appflow", self.appflow)?;
        }
        if self.tileglide != old.tileglide {
            if self.tileglide {
                apply_kwin_effect("maximizeEnabled", "maximize", false)?;
            }
            apply_kwin_effect("tileglideEnabled", "tileglide", self.tileglide)?;
        }
        if self.desktopdots != old.desktopdots {
            apply_desktop_dots(self.desktopdots)?;
        }
        if self.pinshot_watch != old.pinshot_watch {
            run(
                "systemctl",
                &[
                    "--user",
                    if self.pinshot_watch {
                        "enable"
                    } else {
                        "disable"
                    },
                    "--now",
                    "pinshot-watch.service",
                ],
            )?;
        }
        Ok(())
    }
}

/// 持久化 KWin 特效开关，并确认当前 KWin 会话使用相同的加载状态。
/// @param config_key `kwinrc` 中 `[Plugins]` 下的键名
/// @param effect_name KWin `/Effects` 接口识别的特效名
/// @param enabled 目标启用状态
/// @return 加载状态不一致时报告错误，由表单应用流程回退。
fn apply_kwin_effect(config_key: &str, effect_name: &str, enabled: bool) -> io::Result<()> {
    // 1. 写入持久化配置键。
    run(
        "kwriteconfig6",
        &[
            "--file",
            "kwinrc",
            "--group",
            "Plugins",
            "--key",
            config_key,
            "--type",
            "bool",
            if enabled { "true" } else { "false" },
        ],
    )?;

    // 2. 按当前会话实际状态单独加载或卸载。
    let effect = |method: &str| {
        run(
            "qdbus6",
            &[
                "org.kde.KWin",
                "/Effects",
                &format!("org.kde.kwin.Effects.{method}"),
                effect_name,
            ],
        )
    };
    let loaded = || {
        effect("isEffectLoaded")?
            .parse::<bool>()
            .map_err(|_| io::Error::other(format!("Invalid {effect_name} state")))
    };
    if loaded()? != enabled {
        effect(if enabled {
            "loadEffect"
        } else {
            "unloadEffect"
        })?;
        if loaded()? != enabled {
            return Err(io::Error::other(format!(
                "{effect_name} state did not change"
            )));
        }
    }
    Ok(())
}

/// 持久化虚拟桌面圆点指示器开关，启用时关闭系统重复的 OSD 提示。
fn apply_desktop_dots(enabled: bool) -> io::Result<()> {
    if enabled {
        let _ = run(
            "kwriteconfig6",
            &[
                "--file",
                "kwinrc",
                "--group",
                "Plugins",
                "--key",
                "desktopchangeosdEnabled",
                "--type",
                "bool",
                "false",
            ],
        );
    }
    run(
        "kwriteconfig6",
        &[
            "--file",
            "kwinrc",
            "--group",
            "Plugins",
            "--key",
            "desktopdotsEnabled",
            "--type",
            "bool",
            if enabled { "true" } else { "false" },
        ],
    )?;
    let loaded = run(
        "qdbus6",
        &[
            "org.kde.KWin",
            "/Scripting",
            "org.kde.kwin.Scripting.isScriptLoaded",
            "desktopdots",
        ],
    )?;
    if enabled && loaded != "true" {
        if let Some(home) = env::var_os("HOME") {
            let script = format!(
                "{}/.local/share/kwin/scripts/desktopdots/contents/ui/main.qml",
                home.to_string_lossy()
            );
            let _ = run(
                "qdbus6",
                &[
                    "org.kde.KWin",
                    "/Scripting",
                    "org.kde.kwin.Scripting.loadDeclarativeScript",
                    &script,
                    "desktopdots",
                ],
            );
        }
        run(
            "qdbus6",
            &["org.kde.KWin", "/Scripting", "org.kde.kwin.Scripting.start"],
        )?;
    } else if !enabled && loaded == "true" {
        run(
            "qdbus6",
            &[
                "org.kde.KWin",
                "/Scripting",
                "org.kde.kwin.Scripting.unloadScript",
                "desktopdots",
            ],
        )?;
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
            optics: true,
            tilecorners: true,
            appflow: true,
            tileglide: true,
            desktopdots: true,
            pinshot_watch: true,
            system: SystemStatus {
                power_profile: "power-saver".into(),
                legion_service: "active".into(),
            },
        }
    }

    #[test]
    fn changes_preserve_external_preferences_and_previous_gap() {
        let p = original();
        let mut expected = p.json();
        expected["system"]["power_profile"] = "performance".into();
        let mut next = p.json();
        next["options"]["gap"] = 8.into();
        next["optics"] = false.into();
        next["tilecorners"] = false.into();
        next["appflow"] = false.into();
        next["tileglide"] = false.into();
        next["desktopdots"] = false.into();
        next["pinshot_watch"] = false.into();
        next["options"]["split_pill"] = false.into();
        next["options"]["task_progress"] = false.into();
        next["options"]["edge_glow"] = false.into();
        let after = p
            .edited(&serde_json::json!({"expected": expected, "next": next}))
            .unwrap();
        assert_eq!((after.options.gap, after.options.previous_gap), (8, 6));
        assert_eq!(after.inactive, 10);
        assert!(
            !after.optics
                && !after.tilecorners
                && !after.appflow
                && !after.tileglide
                && !after.desktopdots
                && !after.pinshot_watch
                && !after.options.split_pill
                && !after.options.task_progress
                && !after.options.edge_glow
        );
        assert_eq!(after.system.power_profile, "power-saver");
        next["radius"] = 15.into();
        let changed = after
            .edited(&serde_json::json!({"expected": after.json(), "next": next}))
            .unwrap();
        assert_eq!((changed.radius, changed.inactive), (15, 15));
    }

    #[test]
    fn reject_stale_partial_and_invalid_edits() {
        let p = original();
        let mut change = serde_json::json!({"expected": {}, "next": p.json()});
        assert!(p.edited(&change).is_err());
        change["expected"] = p.json();
        change["expected"]["optics"] = false.into();
        assert!(p.edited(&change).is_err());
        change["expected"] = p.json();
        change["next"]["radius"] = 45.into();
        assert!(p.edited(&change).is_err());
        change["next"]["radius"] = 12.into();
        change["next"]["options"] = serde_json::json!({"gap": 4});
        assert!(p.edited(&change).is_err());
    }
}
