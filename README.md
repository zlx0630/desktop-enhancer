# Desktop Enhancer

[![CI](https://github.com/zlx0630/desktop-enhancer/actions/workflows/ci.yml/badge.svg)](https://github.com/zlx0630/desktop-enhancer/actions/workflows/ci.yml)
![KDE Plasma 6](https://img.shields.io/badge/KDE%20Plasma-6%20%2F%20KWin%20Wayland-1d99f3)
![Rust + Qt6](https://img.shields.io/badge/Stack-Rust%202024%20%C2%B7%20Qt6%20%C2%B7%20QML-22b896)
[![License](https://img.shields.io/badge/License-GPL--3.0--or--later-blue.svg)](LICENSE)

面向 **KDE Plasma 6 / KWin Wayland** 的轻量双屏桌面增强套件，使用 Rust 工作区 + Qt6/QML + KWin 插件构建。面板、窗口管理器与边缘留白服务各自按需运行，无额外重型常驻守护进程。

![桌面增强设置](docs/settings.png)

## 核心特性

| 模块 | 说明 |
| --- | --- |
| **顶栏液态玻璃 & 光学折射** (`glass/`, `enhancer_optics`) | 实时采样模糊背景进行边缘折射、曲面菲涅尔亮边、棱镜微色散、顶栏指针追光边、下沿环境溢光、跨屏过门光缝与 HDR/sRGB 自适应字色，自动提取本屏壁纸主色同步到顶栏、弹窗、选中条与 KDE 应用；保留图标与缩略图原色。 |
| **分屏窗口标题 & 消息灵动岛** (`plasma/`) | 双屏各自维护最近活动窗口标题；主屏时钟集成未读消息预览、抵达流光、长文本平滑滚动、亮度/音量调节胶囊（末端光点与过载区呼吸）、Fn+Q 电源档位语义光波，以及带指针追光与亮色壁纸字色自适应的消息中心。 |
| **悬浮分屏 & 拼接圆角** (`gaps/`, `kwin/`, `tilecorners/`) | 4–8 px 工作区留白、边距自动修正、跨屏移窗鼠标跟随与层级置前；相邻平铺内角在 T 形 / 十字交点动态收拢，焦点微光平滑过渡。 |
| **液态玻璃窗口切换器** (`tabbox/enhancer_liquid_preview`) | Alt+Tab 竖排列表 + 右侧实时窗口大图预览，带滑动高光、预览边框、最小化状态标与快切加速，松开立即释放模糊与缩略图。 |
| **窗口与弹窗动效** (`effects/`) | 包含顶栏神灯（`panellamp`，170–210 ms）、任务图标展开（`appflow`，175/135/125 ms）、最大化与分屏变形（`tileglide`，160 ms OutQuint）、拖动微倾（`draginset`）、跨屏接力（`screenpass`）、顶栏弹窗展开（`panelbloom`）、焦点提亮（`softfocusrise`）与壁纸景深（`wallfocus`）。 |
| **输入法、贴图与菜单** (`extras/`) | Fcitx 5「流光 · 竖排」主题与猫耳/流光动效、状态提示模块（`libenhancermodeseal.so`）、截图置顶工具 [pinshot](extras/pinshot/README.md)、Union 右键菜单样式。 |
| **Legion 三档 CPU 策略** (`power/`) | 可选独立 Rust 系统服务 `legion-power-profiles`，监听 KDE 档位、Fn+Q 与供电变化，同步 AMD `amd-pstate-epp` 频率上限与 EPP。 |

## 设置中心

运行 `desktop-enhancer-settings` 或在应用菜单搜索「桌面增强设置」：

| 分类 | 可调选项 |
| --- | --- |
| **窗口与布局** | 留白（4–8 px）、圆角（0–32 px）、悬浮分屏、自动修正边距、鼠标跟随移屏、移屏后置前、分屏拼接圆角（`tilecorners`） |
| **顶部面板** | 分屏窗口标题、消息灵动岛、KDE 全局模糊、液态玻璃光学折射（`enhancer_optics`） |
| **窗口动画** | 顶栏神灯（`panellamp`）、任务图标展开（`appflow`）、最大化与分屏变形（`tileglide`）、拖动微倾、跨屏接力、焦点提亮、壁纸景深 |
| **节能** | 电池供电 / 前台全屏自动暂停装饰动画；只读展示当前电源档位与 `legion-power-profiles` 服务状态 |

所有配置均经 `desktop-enhancer` Rust 后端原子校验与写入（`~/.config/desktop-enhancer.json` 与对应 `kwinrc` 键），支持乐观锁冲突检查与失败回退；设置卡片支持指针追光边线，应用成功时顶边掠过确认流光，切换只读电源档位不会打断正在编辑的草稿。

## 环境依赖

- Rust 2024 / Cargo
- CMake ≥ 3.22、Ninja、C++20
- Qt ≥ 6.9（QML / Quick / DBus / ShaderTools）
- LibTaskManager、KWayland、KF6 WindowSystem、KF6 Config
- GTK 3、`gtk-layer-shell`、`libdbus-1-dev`、`pkg-config`
- 可选测试工具：Python 3（`dbus-python`、`PyGObject`）、Node.js 22、`qml6`、`qdbus6`、`dbus-run-session`

## 构建、安装与测试

```sh
# 1. 配置并构建（启用光学折射特效加 -DDESKTOP_BUILD_OPTICS=ON）
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DDESKTOP_BUILD_OPTICS=ON
CARGO_BUILD_JOBS=3 cmake --build build --parallel 3

# 2. 暂存安装
cmake --install build --prefix "$PWD/build/stage"

# 3. 验证
DBUS_SESSION_BUS_ADDRESS="unix:path=$PWD/build/no-bus" ctest --test-dir build -j 2 --output-on-failure
cargo fmt --all -- --check
cargo clippy --locked --workspace --all-targets -- -D warnings
cargo test --locked --workspace
node --test tests/*.mjs
python3 tests/switch_test.py build/stage
```

常用单独安装组件：

```sh
# 窗口切换器与共享玻璃材质
cmake --install build --prefix "$HOME/.local" --component window-switcher

# 光学折射 KWin 特效与加载器
cmake --install build --prefix "$HOME/.local" --component optics
```

## 目录结构

```text
core/        Rust 配置契约、默认值与校验
glass/       共享液态玻璃 QML / GLSL 材质、文字布局与光学折射 KWin 插件（optics/）
plasma/      顶栏标题、消息灵动岛与壁纸取色（libdesktop_plasma_runtime.so）
kwin/        合并窗口布局脚本与输入法动效状态机（Rust + QML）
gaps/        屏幕四边留白守护服务（Rust + GTK Layer Shell）
effects/     独立 KWin JS/GLSL 特效（appflow、panellamp、panelbloom、draginset 等）
tabbox/      Alt+Tab 液态玻璃大图预览切换器
tilecorners/ 本地分屏拼接圆角特效（基于 KDE-Rounded-Corners）
settings/    Qt Quick 设置中心与 Rust CLI 后端
power/       UPower/全屏状态监听与可选 Legion 三档 CPU 策略服务
extras/      pinshot 截图贴图、Fcitx 5 流光主题与 Union 菜单样式
scripts/     原子迁移与回滚工具
tests/       Node.js 特效单测、Wayland 集成测试与安装回滚测试
docs/        详细架构文档、部署记录与截图
```

## 更多文档

- [详细架构、参数与本机迁移说明](docs/architecture.md)
- [部署与验证记录](docs/verification.md)
- [分屏拼接圆角（tilecorners）](tilecorners/README.md)
- [Fcitx 5 流光主题与模式提示模块](extras/ime/README.md)
- [pinshot 截图贴图](extras/pinshot/README.md)

## 许可

仓库主体采用 [GNU GPL v3.0 or later](LICENSE)。`effects/` 中独立的 KWin JavaScript 特效及消息灵动岛插件元数据中标注为 `MIT` 的部分按其 `metadata.json` 声明执行。
