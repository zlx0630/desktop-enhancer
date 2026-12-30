use super::{PLATFORM, PPD, PPD_PATH, Result, current, reconcile};
use dbus::{
    Message, MessageType,
    arg::PropMap,
    blocking::Connection,
    channel::{BusType, Channel},
};
use std::{
    fs::File,
    io::{self, Read, Seek},
    os::fd::AsRawFd,
    path::Path,
    time::{Duration, Instant},
};

const UPOWER: &str = "org.freedesktop.UPower";

/// @param message 系统总线按订阅条件投递的消息。
/// @return 需要重新读取策略的事件名称。忽略电量百分比和休眠前通知。
fn trigger(message: &Message) -> Option<&'static str> {
    if message.msg_type() != MessageType::Signal {
        return None;
    }
    // 1. 只使用通知作为触发条件，档位一律另从系统服务读取。
    let member = message.member()?;
    match &*member {
        "PropertiesChanged" => {
            let (iface, changed, invalid) = message.read3::<String, PropMap, Vec<String>>().ok()?;
            let touched = |key: &str| changed.contains_key(key) || invalid.iter().any(|k| k == key);
            match iface.as_str() {
                PPD if touched("ActiveProfile") => Some("profile"),
                UPOWER if touched("OnBattery") => Some("charger"),
                _ => None,
            }
        }
        // 2. 唤醒和电源服务重新注册时，即使档位相同也需要复核。
        "PrepareForSleep" if message.read1::<bool>().ok() == Some(false) => Some("resume"),
        "NameOwnerChanged" if !message.read3::<String, String, String>().ok()?.2.is_empty() => {
            Some("service")
        }
        _ => None,
    }
}

/// @return 已监听桌面档位、充电器、唤醒和电源服务重启事件的连接。注册失败交给 systemd 重试。
fn subscribe() -> Result<Connection> {
    // 1. 让总线和固件通知共用一个阻塞等待，不启动监控子进程。
    let mut channel = Channel::get_private(BusType::System)?;
    channel.set_watch_enabled(true);
    let bus = Connection::from(channel);
    // 2. 在系统总线过滤来源与对象，避免被设备列表的高频更新唤醒。
    for (service, path) in [(PPD, PPD_PATH), (UPOWER, "/org/freedesktop/UPower")] {
        bus.add_match_no_cb(&format!(
            "type='signal',sender='{service}',path='{path}',interface='org.freedesktop.DBus.Properties',member='PropertiesChanged',arg0='{service}'"
        ))?;
        bus.add_match_no_cb(&format!(
            "type='signal',sender='org.freedesktop.DBus',interface='org.freedesktop.DBus',member='NameOwnerChanged',arg0='{service}'"
        ))?;
    }
    bus.add_match_no_cb("type='signal',sender='org.freedesktop.login1',path='/org/freedesktop/login1',interface='org.freedesktop.login1.Manager',member='PrepareForSleep'")?;
    Ok(bus)
}

/// @param bus 已注册的系统总线。
/// @param platform 固件档位文件，通过 POLLPRI 监听 Fn+Q。
/// @param deadline 下一次复核时刻，无待处理事件时无限等待。
/// @return 新事件来源或到期标记。总线断开或固件文件失效时退出重连。
fn wait(
    bus: &Connection,
    platform: &mut File,
    deadline: Option<Instant>,
) -> Result<Option<&'static str>> {
    loop {
        // 1. 同步读取档位时也可能收到信号，先清空库内队列再阻塞。
        let channel = bus.channel();
        while let Some(message) = channel.blocking_pop_message(Duration::ZERO)? {
            if let Some(reason) = trigger(&message) {
                return Ok(Some(reason));
            }
        }
        let timeout = match deadline {
            Some(at) if at <= Instant::now() => return Ok(None),
            Some(at) => at.saturating_duration_since(Instant::now()).as_millis() as i32 + 1,
            None => -1,
        };
        // 2. 等待系统事件。sysfs 的变更常同时带 POLLERR，必须从头读取确认。
        let watch = channel.watch();
        let mut fds = [
            libc::pollfd {
                fd: watch.fd,
                events: libc::POLLIN | if watch.write { libc::POLLOUT } else { 0 },
                revents: 0,
            },
            libc::pollfd {
                fd: platform.as_raw_fd(),
                events: libc::POLLPRI,
                revents: 0,
            },
        ];
        // SAFETY: 两个描述符在阻塞调用期间保持打开，数组长度与传给 poll 的元素数一致。
        if unsafe { libc::poll(fds.as_mut_ptr(), fds.len() as _, timeout) } < 0 {
            let error = io::Error::last_os_error();
            if error.kind() == io::ErrorKind::Interrupted {
                continue;
            }
            return Err(error.into());
        }
        if fds[1].revents & libc::POLLPRI != 0 {
            platform.rewind()?;
            platform.read_to_string(&mut String::new())?;
            return Ok(Some("firmware"));
        }
        if fds
            .iter()
            .any(|fd| fd.revents & (libc::POLLNVAL | libc::POLLHUP | libc::POLLERR) != 0)
        {
            return Err("系统总线或平台通知已断开".into());
        }
    }
}

/// @param cpu CPU 策略根目录。
/// @return 事件通道故障时返回错误，单次调频失败只重试本轮，后续事件仍可接管。
pub fn run(cpu: &Path) -> Result<()> {
    let bus = subscribe()?;
    let mut platform = File::open(PLATFORM)?;
    platform.read_to_string(&mut String::new())?;
    let mut reason = "start";
    let mut deadline = Some(Instant::now());
    let mut attempt = 0;
    let mut previous = None;
    // 一轮内对延迟写入做两次复核，失败时再退避重试。事件停止后不再定时唤醒。
    let delays = [220, 900, 2_000, 5_000];
    loop {
        // 1. 多次快速切换合并到最后一次，每次到期都重新读档。
        if let Some(event) = wait(&bus, &mut platform, deadline)? {
            attempt = 0;
            reason = event;
            deadline = Some(Instant::now() + Duration::from_millis(80));
            continue;
        }
        // 2. 供电状态切换可能让系统重设 EPP 和 Boost，核对完整结果后才记录成功。
        let result = current(&bus).and_then(|p| Ok((p, reconcile(cpu, Some(p), false)?)));
        let failed = result.is_err();
        match result {
            Ok((profile, (count, writes))) => {
                if previous != Some(profile) || writes != 0 || attempt == 0 {
                    println!(
                        "已验证 event={reason} previous={previous:?} profile={profile:?} policies={count} writes={writes}"
                    );
                }
                previous = Some(profile);
            }
            Err(e) => eprintln!("未完成 event={reason} attempt={attempt} error={e}"),
        }
        // 3. 新事件到来时取消旧计划，稳定或重试耗尽后回到阻塞等待。
        deadline = if failed || attempt < 2 {
            delays
                .get(attempt)
                .map(|ms| Instant::now() + Duration::from_millis(*ms))
        } else {
            None
        };
        attempt += 1;
    }
}
