//! 独立系统服务。平台档位和调速器由 power-profiles-daemon 管理，服务只调整 AMD CPU 策略。
mod events;

use dbus::blocking::{Connection, stdintf::org_freedesktop_dbus::Properties};
use std::{env, fs, io, path::Path, time::Duration};

type Result<T> = std::result::Result<T, Box<dyn std::error::Error>>;
const CPU: &str = "/sys/devices/system/cpu/cpufreq";
const PLATFORM: &str = "/sys/firmware/acpi/platform_profile";
const PPD: &str = "org.freedesktop.UPower.PowerProfiles";
const PPD_PATH: &str = "/org/freedesktop/UPower/PowerProfiles";

#[derive(Clone, Copy, Debug, PartialEq)]
enum Profile {
    Saver,
    Balanced,
    Performance,
}

impl Profile {
    /// 只在固件和桌面档位一致后应用，避免 Fn+Q 切换中途写回旧档。
    /// @param active 当前桌面电源档位。
    /// @param platform 固件的实时模式。
    /// @return 约定的三档之一，未知或过渡状态保持原值并报告错误。
    fn resolve(active: &str, platform: &str) -> Result<Self> {
        // 匹配本机实际支持的模式，保留固件自定义档位。
        match (active, platform) {
            ("power-saver", "low-power") => Ok(Self::Saver),
            ("balanced", "balanced" | "balanced-performance") => Ok(Self::Balanced),
            ("performance", "performance") => Ok(Self::Performance),
            _ => Err(format!("档位未同步或不受支持 active={active} platform={platform}").into()),
        }
    }

    /// @param max 开启 Boost 后内核报告的频率上限，单位 kHz。
    /// @return 当前档位的上限与 EPP。性能档按每个策略的硬件能力放开。
    fn target(self, max: u32) -> (u32, &'static str) {
        match self {
            Self::Saver => (max.min(3_600_000), "balance_power"),
            Self::Balanced => (max.min(4_200_000), "balance_performance"),
            Self::Performance => (max, "performance"),
        }
    }
}

/// @param file 内核属性路径。
/// @return 去掉结尾换行后的实际值，失败时保留路径。
fn read(file: &Path) -> io::Result<String> {
    fs::read_to_string(file)
        .map(|s| s.trim().to_owned())
        .map_err(|e| io::Error::new(e.kind(), format!("{}: {e}", file.display())))
}

/// @param file 当前策略属性。
/// @param value 该档位的目标值。
/// @param check 只读验收时禁止修复差异。
/// @return 是否执行了写入。只读模式发现偏差或写入失败均报告错误。
fn ensure(file: &Path, value: &str, check: bool) -> Result<bool> {
    // 1. 对已生效的属性不发起写入，避免再次触发驱动调频。
    let current = read(file)?;
    if current == value {
        return Ok(false);
    }
    if check {
        return Err(format!("{} 当前={current} 期望={value}", file.display()).into());
    }
    // 2. 只写固定属性和受支持的目标值，整轮完成后再统一回读。
    fs::write(file, value).map_err(|e| format!("{} {current} -> {value}: {e}", file.display()))?;
    Ok(true)
}

/// @param dir 一个在线 CPU 调频策略目录。
/// @param profile 目标档位，卸载时为空，只解除限频，原生 EPP 由系统服务重设。
/// @param check 只读验收。
/// @return 该策略发生变动的属性数。驱动不匹配、限频冲突时拒绝强行修改。
fn policy(dir: &Path, profile: Option<Profile>, check: bool) -> Result<usize> {
    // 1. Boost 会影响内核报告的最高频率，先启用再读取上限。
    if read(&dir.join("scaling_driver"))? != "amd-pstate-epp" {
        return Err("仅支持 amd-pstate-epp".into());
    }
    let mut writes = usize::from(ensure(&dir.join("boost"), "1", check)?);
    let max = read(&dir.join("cpuinfo_max_freq"))?.parse::<u32>()?;
    let (cap, epp) = profile.map_or((max, ""), |p| p.target(max));
    // 2. 不改内核下限或用户的调速器。性能档取消自定义上限。
    if cap == 0 || cap < read(&dir.join("scaling_min_freq"))?.parse()? {
        return Err(format!("上限 {cap} kHz 超出当前策略范围").into());
    }
    writes += usize::from(ensure(
        &dir.join("scaling_max_freq"),
        &cap.to_string(),
        check,
    )?);
    if profile.is_some() {
        writes += usize::from(ensure(
            &dir.join("energy_performance_preference"),
            epp,
            check,
        )?);
    }
    Ok(writes)
}

/// @param cpu 内核 cpufreq 根目录。
/// @param profile 本轮统一目标，空值表示解除限频。
/// @param check 是否只读取并校验。
/// @return 验证通过的策略数和写入数。单个策略失败不跳过其余策略。
fn reconcile(cpu: &Path, profile: Option<Profile>, check: bool) -> Result<(usize, usize)> {
    // 1. 每轮重新枚举策略，同一组共享频率的 CPU 只处理一次。
    let mut count = 0;
    let mut writes = 0;
    let mut errors = Vec::new();
    for entry in fs::read_dir(cpu)? {
        let entry = entry?;
        let name = entry.file_name();
        let name = name.to_string_lossy();
        if !name
            .strip_prefix("policy")
            .is_some_and(|id| id.parse::<u32>().is_ok())
        {
            continue;
        }
        count += 1;
        match policy(&entry.path(), profile, check) {
            Ok(n) => writes += n,
            Err(e) => errors.push(format!("{name}: {e}")),
        }
    }
    // 2. 避免将部分生效当作成功。写入后再核实所有属性，覆盖驱动联动改变的值。
    if count == 0 {
        return Err("没有在线 CPU 策略".into());
    }
    if !errors.is_empty() {
        return Err(format!("失败 {}/{}，首项 {}", errors.len(), count, errors[0]).into());
    }
    if writes > 0 {
        // 3. 内核异步更新频率限制。最多等 60 毫秒，只重读不重写，卸载解除限频也要等到读回。
        let mut result = reconcile(cpu, profile, true);
        for ms in [4, 12, 44] {
            if result.is_ok() {
                break;
            }
            std::thread::sleep(Duration::from_millis(ms));
            result = reconcile(cpu, profile, true);
        }
        let (verified, _) = result?;
        if verified != count {
            return Err("校验期间在线策略数量变化".into());
        }
    }
    Ok((count, writes))
}

/// @param bus 系统总线。
/// @return 同步后的配置，查询失败时不沿用过期的档位。
fn current(bus: &Connection) -> Result<Profile> {
    let active: String = bus
        .with_proxy(PPD, PPD_PATH, Duration::from_secs(2))
        .get(PPD, "ActiveProfile")?;
    Profile::resolve(&active, &read(Path::new(PLATFORM))?)
}

fn main() -> Result<()> {
    // 1. 还原入口不依赖电源服务在线。默认校验 Legion R9000P ARX8，支持环境变量指定兼容机型。
    let expected =
        env::var("LEGION_POWER_PRODUCT_VERSION").unwrap_or_else(|_| "Legion R9000P ARX8".into());
    if read(Path::new("/sys/class/dmi/id/product_version"))? != expected {
        return Err("未适配的机器型号".into());
    }
    let cpu = Path::new(CPU);
    match env::args().skip(1).collect::<Vec<_>>().as_slice() {
        [arg] if arg == "--reset" => {
            let (count, writes) = reconcile(cpu, None, false)?;
            println!("已解除限频 policies={count} writes={writes}");
        }
        [arg] if arg == "--check" => {
            let bus = Connection::new_system()?;
            let profile = current(&bus)?;
            let (count, _) = reconcile(cpu, Some(profile), true)?;
            println!("校验通过 profile={profile:?} policies={count}");
        }
        // 2. 常驻模式先订阅再读取，避免启动阶段丢失切换事件。
        [] => events::run(cpu)?,
        _ => return Err("用法: legion-power-profiles [--check|--reset]".into()),
    }
    Ok(())
}

#[cfg(test)]
mod tests;
