//! 候选窗提交新画面时触发反馈，KWin 绘制时按单调时钟推进。只保存运动状态。
#[cxx::bridge(namespace = "desktop_ime")]
mod ffi {
    /// 状态提示与候选窗分开计时，窗口内容重绘不会重播边缘流光。
    #[derive(Default)]
    struct SealFrame {
        /// 0 沿用原始输入面板，1 中文，2 英文，3 大写锁定。
        mode: u32,
        /// 静止和关闭动画时停止连续重绘。
        repaint: bool,
        /// 右上角印记的高度，单位逻辑像素。
        ear: f32,
        /// 右上角圆角半径，单位逻辑像素。
        radius: f32,
        /// 中英文光头相对整圈的角度比例，锁定态为两侧合拢进度。
        sweep: f32,
        /// 沿边流光的不透明度。
        power: f32,
        /// 整枚提示退出时的不透明度。
        opacity: f32,
        /// 整枚提示入场微弹缩放比例（0.86→1.0）。
        scale: f32,
    }

    /// 静止时仅检查 repaint，KWin 沿用着色器的静止参数。
    #[derive(Default)]
    struct ImeFrame {
        /// 本帧有动效，需要继续重绘候选窗。
        repaint: bool,
        /// 候选窗入场不透明度（0→1）。
        appear: f32,
        /// 猫耳生长比例，允许轻微回弹。
        ear_grow: f32,
        /// 左耳偏移。
        twitch_left: f32,
        /// 右耳偏移。
        twitch_right: f32,
        /// 内耳收到流光后的亮度。
        ear_glow: f32,
        /// 顶边流光的行程，达到 1 后隐藏。
        streak: f32,
        /// 猫眼纵向开合比例。
        blink_scale: f32,
        /// 选中行滚珠的弹性形变。
        bead_squash: f32,
        /// 连打时小气泡的剩余生命比例。
        mini_life: f32,
        /// 滚珠纵向坐标（逻辑像素，<=0 时回退至行中心）。
        bead_y: f32,
        /// 滚珠纵向滑行速度（用于拉伸变形）。
        bead_vel: f32,
    }

    extern "Rust" {
        fn seal_frame(mode: u32, elapsed_ms: i64, scale_ms: i32) -> SealFrame;
        type ImeAnimation;
        fn new_animation() -> Box<ImeAnimation>;
        fn reset(self: &mut ImeAnimation);
        fn pulse(self: &mut ImeAnimation, now_ms: i64, scale_ms: i32);
        fn set_row(self: &mut ImeAnimation, now_ms: i64, scale_ms: i32, row: i32, total: i32);
        fn frame(
            self: &mut ImeAnimation,
            now_ms: i64,
            scale_ms: i32,
            width: i32,
            height: i32,
        ) -> ImeFrame;
    }
}

/// 提示出现即显示完整文字，沿边光和猫耳只修饰状态变化。
/// @param mode Fcitx 发出的模式编号，未知状态保留原面板
/// @param elapsed_ms 本次提示经过的单调时间，单位毫秒
/// @param scale_ms KWin 对 100 毫秒基准时长的换算结果，单位毫秒
/// @return 当前绘制参数，提示过期后停止重绘
fn seal_frame(mode: u32, elapsed_ms: i64, scale_ms: i32) -> ffi::SealFrame {
    // 事件循环繁忙时原生窗口可能晚一帧销毁，短暂保持退场末帧，防止旧底框闪回。
    if !(1..=3).contains(&mode) || !(0..900).contains(&elapsed_ms) {
        return ffi::SealFrame::default();
    }
    let ease = |t: f32| {
        let t = t.clamp(0.0, 1.0);
        t * t * (3.0 - 2.0 * t)
    };
    // 1. 关闭动画时直接显示静态标记。限制慢速倍率，给落定和退出保留时间。
    let animated = scale_ms > 1;
    let t = if animated {
        elapsed_ms as f32 / (scale_ms as f32 / 100.0).clamp(0.25, 1.5)
    } else {
        600.0
    };
    let rise = ease(t / 84.0) * (1.0 - ease((t - 125.0) / 188.0));
    let (ear, radius, duration) = match mode {
        1 => (3.35 + 1.44 * rise, 11.0 - 1.65 * rise, 310.0),
        2 => (3.10 - 0.65 * rise, 12.5, 158.0),
        _ => (3.25, 10.0, 135.0),
    };
    // 2. 中文柔和起落，英文匀速快扫。锁定时两侧光束相接后保留整圈。
    let p = (t / duration).min(1.0);
    let travel = if mode == 2 { p } else { ease(p) };
    let sweep = if mode == 3 {
        travel
    } else {
        (-3.03 + 6.4 * travel) / std::f32::consts::TAU
    };
    let power = (0.32 + p * 3.0).min((1.0 - p) * 2.9).min(1.0);
    // 3. 静止段不占用刷新周期，宿主在退出前唤醒一次。退出与 Fcitx 的 600 毫秒计时同步。
    let fading = animated && (493..600).contains(&elapsed_ms);
    let moving_until = if mode == 3 { duration } else { 313.0 };
    let scale = if animated {
        let s = (t / 105.0).clamp(0.0, 1.0);
        0.86 + 0.14 * (1.0 - (1.0 - s).powi(4))
    } else {
        1.0
    };
    ffi::SealFrame {
        mode,
        repaint: animated && (t < moving_until || fading),
        ear,
        radius,
        sweep,
        power,
        opacity: if animated {
            1.0 - ease((elapsed_ms - 493) as f32 / 107.0)
        } else {
            1.0
        },
        scale,
    }
}

#[derive(Default)]
struct Spring {
    /// 当前形变。
    position: f32,
    /// 每秒形变量。
    velocity: f32,
}

impl Spring {
    /// 按原有半隐式欧拉积分更新弹簧，限制形变以免越过玻璃边界。
    /// @param dt 按系统动画倍率折算的帧间隔，单位秒
    /// @param target 静止位置
    /// @param stiffness 回弹强度
    /// @param damping 速度阻尼
    /// @param range 允许的最小和最大形变
    fn step(&mut self, dt: f32, target: f32, stiffness: f32, damping: f32, range: (f32, f32)) {
        self.velocity += ((target - self.position) * stiffness - self.velocity * damping) * dt;
        self.position = (self.position + self.velocity * dt).clamp(range.0, range.1);
    }
}

#[derive(Default)]
struct ImeAnimation {
    /// 上一次候选内容更新的单调时间，单位毫秒。
    last_pulse_ms: Option<i64>,
    /// 下一次更新是否轻抖右耳，首帧从左耳开始。
    right_next: bool,
    /// 选中行目标归一化坐标（<0 表示未提供行信息，回退到着色器行中心）。
    row_target: f32,
    /// 滚珠纵向弹簧位置。
    row_spring: Spring,
    /// 收敛后释放这轮运动，保留左右耳交替顺序。
    motion: Option<Motion>,
}

#[derive(Default)]
struct Motion {
    /// 上一帧的单调时间，单位毫秒。
    last_tick_ms: i64,
    /// 猫耳保持展开的截止时间，单位毫秒。
    hold_until_ms: i64,
    /// 双耳共同的展开高度。
    grow: Spring,
    /// 左右耳独立的轻抖。
    twitch: [Spring; 2],
    /// 从拼音一侧到猫耳的单程进度。
    streak: f32,
    /// 流光到达时内耳高光的剩余强度。
    ear_glow: f32,
    /// 猫耳展开后累积的睁眼秒数。
    blink_timer: f32,
    /// 当前眨眼动作的剩余比例。
    blink_progress: f32,
    /// 滚珠受力后的拉伸和回弹。
    bead: Spring,
    /// 连打气泡的剩余生命比例。
    mini_life: f32,
}

/// @return 每个 KWin 特效实例独占的动效状态，按键和绘制过程中无需分配内存。
fn new_animation() -> Box<ImeAnimation> {
    Box::new(ImeAnimation {
        row_target: -1.0,
        ..ImeAnimation::default()
    })
}

impl ImeAnimation {
    /// 切换候选窗时清空旧窗口的进度、行位置和连打记录。
    fn reset(&mut self) {
        *self = Self {
            row_target: -1.0,
            ..Self::default()
        };
    }

    /// 更新当前高亮候选行位置，驱动嘿咻滚珠纵向弹性滑渡。
    fn set_row(&mut self, now_ms: i64, scale_ms: i32, row: i32, total: i32) {
        if row < 0 || total <= 0 {
            self.row_target = -1.0;
            self.row_spring = Spring::default();
            return;
        }
        let norm = ((row as f32 + 0.5) / total as f32).clamp(0.0, 1.0);
        if self.row_target < 0.0 || scale_ms <= 1 {
            self.row_target = norm;
            self.row_spring = Spring {
                position: norm,
                velocity: 0.0,
            };
            return;
        }
        if (norm - self.row_target).abs() > 0.001 {
            self.row_target = norm;
            let motion = self.motion.get_or_insert_with(|| Motion {
                last_tick_ms: now_ms,
                blink_timer: 1.1,
                streak: 1.0,
                ..Motion::default()
            });
            motion.bead.velocity = (motion.bead.velocity - 6.0).clamp(-24.0, 24.0);
        }
    }

    /// 接收候选内容更新，系统关闭动画时忽略。
    /// @param now_ms 当前候选窗的单调时间，单位毫秒
    /// @param scale_ms KWin 对 200 毫秒基准时长的换算结果，单位毫秒
    fn pulse(&mut self, now_ms: i64, scale_ms: i32) {
        if scale_ms <= 1 {
            return;
        }
        // 1. 同一束光走完才能重新出发，连打时不打断行程，停手后也不补播。
        let speed = (scale_ms as f32 / 200.0).max(0.25);
        let motion = self.motion.get_or_insert_with(|| Motion {
            last_tick_ms: now_ms,
            blink_timer: 1.1,
            ..Motion::default()
        });
        if motion.streak >= 1.0 {
            motion.streak = 0.0;
        }

        // 2. 延长猫耳停留至 1.9 秒，保证停顿选词期间可以自然看到眨眼动作。
        motion.hold_until_ms = now_ms + (1900.0 * speed) as i64;
        let ear = &mut motion.twitch[usize::from(self.right_next)];
        self.right_next = !self.right_next;
        ear.velocity = (ear.velocity + 0.24).clamp(-0.55, 0.55);
        motion.bead.velocity = (motion.bead.velocity - 14.0).clamp(-24.0, 24.0);
        let rapid = self
            .last_pulse_ms
            .is_some_and(|last| now_ms - last < (280.0 * speed) as i64);
        self.last_pulse_ms = Some(now_ms);
        if rapid && motion.mini_life <= 0.15 {
            motion.mini_life = 1.0;
        }
    }

    /// 只在候选窗实际绘制时推进动画。单行提示、窄窗和关闭动画时不追加重绘。
    /// @param now_ms 当前候选窗的单调时间，单位毫秒
    /// @param scale_ms KWin 对 100 毫秒基准时长的换算结果，单位毫秒
    /// @param width 玻璃宽度，单位逻辑像素
    /// @param height 玻璃高度，单位逻辑像素
    /// @return 本帧的着色器参数和下一帧重绘请求
    fn frame(&mut self, now_ms: i64, scale_ms: i32, width: i32, height: i32) -> ffi::ImeFrame {
        let speed = (scale_ms as f32 / 100.0).max(0.25);
        let appear = if scale_ms <= 1 {
            1.0
        } else {
            let t = (now_ms.max(0) as f32 / (105.0 * speed)).clamp(0.0, 1.0);
            1.0 - (1.0 - t).powi(5)
        };
        let bead_y_now = if self.row_target >= 0.0 && height >= 60 {
            5.0 + self.row_spring.position * (height - 10).max(1) as f32
        } else {
            -1.0
        };
        let row_moving = self.row_target >= 0.0
            && ((self.row_spring.position - self.row_target).abs() >= 0.002
                || self.row_spring.velocity.abs() >= 0.02);
        if height < 60 || width < 110 || scale_ms <= 1 {
            return ffi::ImeFrame {
                appear: 1.0,
                bead_y: bead_y_now,
                ..ffi::ImeFrame::default()
            };
        }
        let Some(motion) = &mut self.motion else {
            return ffi::ImeFrame {
                repaint: row_moving,
                appear: 1.0,
                blink_scale: 1.0,
                bead_y: bead_y_now,
                ..ffi::ImeFrame::default()
            };
        };

        // 1. 限制掉帧后的积分步长，按最后一次输入决定猫耳保持展开还是收回。
        let dt = (now_ms - motion.last_tick_ms).clamp(1, 50) as f32 / 1000.0 / speed;
        motion.last_tick_ms = now_ms;
        let holding = now_ms < motion.hold_until_ms;
        let target = if holding { 1.0 } else { 0.0 };
        let (stiffness, damping) = if target > motion.grow.position {
            (320.0, 20.0)
        } else {
            (120.0, 17.0)
        };
        motion
            .grow
            .step(dt, target, stiffness, damping, (0.0, 1.15));
        for ear in &mut motion.twitch {
            ear.step(dt, 0.0, 360.0, 16.0, (-0.35, 0.35));
        }
        motion.bead.step(dt, 0.0, 420.0, 16.0, (-1.5, 1.5));
        if self.row_target >= 0.0 {
            self.row_spring
                .step(dt, self.row_target, 380.0, 24.0, (0.0, 1.0));
        }
        motion.mini_life = (motion.mini_life - dt / 0.34).max(0.0);

        // 2. 流光进入耳根时只点亮一次内耳，跨帧掠过触发点也不会漏掉。
        if motion.streak < 1.0 {
            let previous = motion.streak;
            motion.streak += dt / 0.21;
            if previous < 0.82 && motion.streak >= 0.82 {
                motion.ear_glow = 1.0;
            }
        }
        motion.ear_glow *= (-dt / 0.22).exp();
        if motion.grow.position > 0.35 {
            motion.blink_timer += dt;
            if motion.blink_timer > 2.2 {
                motion.blink_timer = 0.0;
                motion.blink_progress = 1.0;
            }
        }
        motion.blink_progress = (motion.blink_progress - dt / 0.16).max(0.0);

        let bead_y = if self.row_target >= 0.0 {
            5.0 + self.row_spring.position * (height - 10).max(1) as f32
        } else {
            -1.0
        };
        let bead_vel = if self.row_target >= 0.0 {
            (self.row_spring.velocity * 0.16).clamp(-0.48, 0.48)
        } else {
            0.0
        };
        let row_settled = self.row_target < 0.0
            || ((self.row_spring.position - self.row_target).abs() < 0.002
                && self.row_spring.velocity.abs() < 0.02);

        // 3. 各项反馈都已消退时停止重绘，下一次更新从静止状态唤醒。
        if !holding
            && appear >= 0.999
            && row_settled
            && motion.grow.position < 0.004
            && motion.grow.velocity.abs() < 0.02
            && motion.twitch.iter().all(|ear| ear.position.abs() < 0.004)
            && motion.streak >= 1.0
            && motion.ear_glow < 0.01
            && motion.bead.position.abs() < 0.01
            && motion.bead.velocity.abs() < 0.05
            && motion.mini_life <= 0.0
        {
            self.motion = None;
            return ffi::ImeFrame {
                appear: 1.0,
                blink_scale: 1.0,
                bead_y,
                ..ffi::ImeFrame::default()
            };
        }
        ffi::ImeFrame {
            repaint: true,
            appear,
            ear_grow: motion.grow.position,
            twitch_left: motion.twitch[0].position,
            twitch_right: motion.twitch[1].position,
            ear_glow: motion.ear_glow,
            streak: motion.streak,
            blink_scale: (std::f32::consts::PI * motion.blink_progress).cos().abs(),
            bead_squash: motion.bead.position,
            mini_life: motion.mini_life,
            bead_y,
            bead_vel,
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn seals_are_distinct_at_first_glance_and_settle_without_replaying() {
        let cn = seal_frame(1, 100, 100);
        let en = seal_frame(2, 100, 100);
        assert!(cn.ear > 4.7 && en.ear < 2.5 && cn.radius < en.radius);
        assert!(cn.sweep < en.sweep && cn.power > 0.9 && en.power > 0.9);
        assert_eq!(seal_frame(2, 158, 100).power, 0.0);
        assert!(seal_frame(1, 158, 100).power > 0.9);
        let locked = seal_frame(3, 135, 100);
        assert!(locked.sweep == 1.0 && !locked.repaint);
        for mode in 1..=3 {
            assert_eq!(seal_frame(mode, 0, 100).opacity, 1.0);
            assert!(seal_frame(mode, 0, 100).scale < 0.9);
            assert_eq!(seal_frame(mode, 120, 100).scale, 1.0);
            assert!(!seal_frame(mode, 475, 500).repaint);
            let fade = seal_frame(mode, 545, 100);
            assert!(fade.repaint && (0.45..0.55).contains(&fade.opacity));
            let still = seal_frame(mode, 545, 1);
            assert!(
                !still.repaint && still.opacity == 1.0 && still.power == 0.0 && still.scale == 1.0
            );
            assert_eq!(seal_frame(mode, 600, 100).opacity, 0.0);
            assert!(!seal_frame(mode, 600, 100).repaint);
            assert_eq!(seal_frame(mode, 900, 100).mode, 0);
        }
        assert_eq!(seal_frame(0, 10, 100).mode, 0);
        assert_eq!(seal_frame(4, 10, 100).mode, 0);
    }

    #[test]
    fn rapid_updates_reach_the_ears_before_typing_stops_without_replaying() {
        for hz in [60, 120, 240] {
            let mut ime = new_animation();
            let mut next_pulse = 0;
            let mut previous = ffi::ImeFrame::default();
            let mut arrivals = Vec::new();
            for tick in 0..=hz * 4 {
                let now = tick * 1000 / hz;
                while next_pulse <= now && next_pulse <= 480 {
                    ime.pulse(next_pulse, 200);
                    next_pulse += 80;
                }
                let frame = ime.frame(now, 100, 188, 248);
                if frame.repaint && previous.repaint && previous.streak < 1.0 {
                    assert!(frame.streak >= previous.streak, "流光尚未走完就回到了起点");
                }
                if frame.ear_glow > previous.ear_glow {
                    assert!(frame.ear_grow > 0.9);
                    arrivals.push(now);
                }
                previous = frame;
            }
            assert_eq!(arrivals.len(), 3);
            assert!(arrivals[1] < 480 && (640..=680).contains(&arrivals[2]));
            assert!(!previous.repaint);
        }
    }

    #[test]
    fn blink_and_row_glide_settle_cleanly() {
        let mut ime = new_animation();
        ime.pulse(0, 200);
        ime.set_row(0, 100, 1, 5);
        let mut blinked = false;
        let mut glided = false;
        let mut early_appear = 1.0_f32;
        for now in (10..=4200).step_by(20) {
            if now == 210 {
                ime.set_row(now, 100, 3, 5);
            }
            let f = ime.frame(now, 100, 188, 248);
            if now == 30 {
                early_appear = f.appear;
            }
            if (900..=1500).contains(&now) && f.ear_grow > 0.9 && f.blink_scale < 0.5 {
                blinked = true;
            }
            if (220..=360).contains(&now) && f.bead_vel.abs() > 0.02 {
                glided = true;
            }
        }
        assert!(early_appear > 0.0 && early_appear < 0.95);
        assert!(blinked, "猫耳停留期间应自然触发一次眨眼");
        assert!(glided, "切换候选行时滚珠应产生纵向滑行速度");
        let idle = ime.frame(4500, 100, 188, 248);
        assert!(!idle.repaint && idle.appear == 1.0 && idle.bead_y > 100.0);
    }

    #[test]
    fn every_pulse_still_moves_the_ears_and_bead() {
        let mut ime = new_animation();
        ime.pulse(0, 200);
        let first = ime.frame(10, 100, 188, 248);
        assert!(first.twitch_left > 0.0 && first.twitch_right == 0.0);
        assert!(first.bead_squash < 0.0 && first.mini_life == 0.0);
        ime.pulse(20, 200);
        let next = ime.frame(20, 100, 188, 248);
        assert!(next.twitch_right > 0.0 && next.mini_life > 0.9);
        assert!(next.bead_squash < first.bead_squash && next.streak > first.streak);
        ime.reset();
        assert!(!ime.frame(0, 100, 188, 248).repaint);
        ime.pulse(0, 200);
        let fresh = ime.frame(10, 100, 188, 248);
        assert_eq!(fresh.streak, first.streak);
        assert_eq!(fresh.twitch_left, first.twitch_left);
        assert_eq!(fresh.mini_life, 0.0);
    }

    #[test]
    fn slow_single_pulse_and_idle_respect_system_timing() {
        let mut ime = new_animation();
        ime.pulse(0, 400);
        for now in (10..=6000).step_by(10) {
            let frame = ime.frame(now, 200, 188, 248);
            match now {
                200 => assert!(frame.streak < 0.5 && frame.ear_glow == 0.0),
                350 => assert!(frame.ear_glow > 0.9),
                500 => assert!(frame.streak >= 1.0 && frame.repaint),
                6000 => assert!(!frame.repaint),
                _ => {}
            }
        }
        ime.pulse(6100, 200);
        assert!(ime.frame(6110, 100, 188, 248).streak < 0.1);
    }

    #[test]
    fn disabled_motion_and_compact_hints_do_not_schedule_repaints() {
        let mut ime = new_animation();
        ime.pulse(0, 1);
        assert!(!ime.frame(10, 100, 188, 248).repaint);
        ime.pulse(20, 200);
        assert!(!ime.frame(30, 1, 188, 248).repaint);
        assert!(!ime.frame(30, 100, 188, 32).repaint);
        assert!(!ime.frame(30, 100, 100, 248).repaint);
    }
}
