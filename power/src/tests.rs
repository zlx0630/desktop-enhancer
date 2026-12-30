use super::*;
use std::path::PathBuf;

struct Policies(PathBuf);
impl Drop for Policies {
    fn drop(&mut self) {
        let _ = fs::remove_dir_all(&self.0);
    }
}

#[test]
fn match_firmware_before_applying() {
    // 桌面、固件不一致时不允许跨档写入。
    for (active, platform, expected) in [
        ("power-saver", "low-power", Profile::Saver),
        ("balanced", "balanced", Profile::Balanced),
        ("balanced", "balanced-performance", Profile::Balanced),
        ("performance", "performance", Profile::Performance),
    ] {
        assert_eq!(Profile::resolve(active, platform).unwrap(), expected);
    }
    assert!(Profile::resolve("power-saver", "performance").is_err());
    assert!(Profile::resolve("balanced", "custom").is_err());
    assert!(Profile::resolve("unknown", "low-power").is_err());
}

#[test]
fn apply_verify_repair_and_release() {
    // 1. 模拟非连续的在线策略和内核全局开关，确保不依赖 cpu0 或固定核心数。
    let path = env::temp_dir().join(format!("legion-test-{}", std::process::id()));
    fs::create_dir(&path).unwrap();
    let tree = Policies(path);
    let root = tree.0.as_path();
    assert!(reconcile(root, Some(Profile::Saver), false).is_err());
    fs::write(root.join("boost"), "1").unwrap();
    let first = root.join("policy1");
    let last = root.join("policy31");
    for dir in [&first, &last] {
        fs::create_dir(dir).unwrap();
        for (file, value) in [
            ("scaling_driver", "amd-pstate-epp"),
            ("boost", "0"),
            ("cpuinfo_max_freq", "5462711"),
            ("scaling_min_freq", "427803"),
            ("scaling_max_freq", "4000000"),
            ("energy_performance_preference", "power"),
        ] {
            fs::write(dir.join(file), value).unwrap();
        }
    }
    // 2. 只读检查不写入，重复应用不扰动驱动，切档后所有字段都符合预期。
    assert!(reconcile(root, Some(Profile::Saver), true).is_err());
    assert_eq!(read(&first.join("boost")).unwrap(), "0");
    for (p, cap, epp) in [
        (Profile::Saver, "3600000", "balance_power"),
        (Profile::Balanced, "4200000", "balance_performance"),
        (Profile::Performance, "5462711", "performance"),
    ] {
        reconcile(root, Some(p), false).unwrap();
        assert_eq!(reconcile(root, Some(p), false).unwrap(), (2, 0));
        for dir in [&first, &last] {
            assert_eq!(read(&dir.join("boost")).unwrap(), "1");
            assert_eq!(read(&dir.join("scaling_max_freq")).unwrap(), cap);
            assert_eq!(
                read(&dir.join("energy_performance_preference")).unwrap(),
                epp
            );
        }
    }
    // 3. 单项不可用时仍处理其余策略，恢复后仅补写差异，解除限频不硬编码最高值。
    fs::write(first.join("scaling_driver"), "unsupported").unwrap();
    assert!(reconcile(root, Some(Profile::Saver), false).is_err());
    assert_eq!(read(&last.join("scaling_max_freq")).unwrap(), "3600000");
    assert_eq!(read(&first.join("scaling_max_freq")).unwrap(), "5462711");
    fs::write(first.join("scaling_driver"), "amd-pstate-epp").unwrap();
    assert_eq!(
        reconcile(root, Some(Profile::Saver), false).unwrap(),
        (2, 2)
    );
    fs::write(last.join("cpuinfo_max_freq"), "5000000").unwrap();
    assert_eq!(reconcile(root, None, false).unwrap(), (2, 2));
    assert_eq!(read(&last.join("scaling_max_freq")).unwrap(), "5000000");
}
