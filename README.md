# Desktop Enhancer

适用于本机 Manjaro、KDE Plasma 6.8.4 和 KWin Wayland 的双屏桌面增强项目。原来两个顶栏项目和四个 KWin 脚本的后续开发集中在这个 Cargo 工作区。面板、窗口管理器和预留边缘的服务各自运行，没有新增常驻进程。

## 本机使用状态

以下状态来自本机 Plasma 配置、KWin 加载状态、用户服务和快捷键的核查。桌面配置变更后按实际状态更新。

### 已替代、已关闭或仅供归档

| 项目 | 当前状态 |
| --- | --- |
| 旧版 `window-title`、`message-island` 独立源码 | **已替代。** 两个组件仍在顶栏使用，当前安装由本项目的 `plasma/` 提供，共用 `libdesktop_plasma_runtime.so`。独立仓库保留旧源码。 |
| 旧 KWin 脚本 `fitwindowmargins`、`floatingtiles`、`raiseonscreenchange`、`followcrossscreenshortcut` | **已替代。** 四个脚本仍已安装，开关已禁用。对应功能由已加载的 `desktop-enhancer` 脚本接管。 |
| Panel Colorizer、旧版 Window Title（`org.kde.windowtitle`） | **已撤出顶栏。** 插件仍已安装。当前顶栏用 `PanelGlass.qml` 和 `com.zlx.windowtitle`。 |
| KDE 原生神灯 `magiclamp`、收缩 `squash`、窗口后滑 `slideback`、缩放开关动画 `scale` | **已关闭。** 窗口置前、最小化和还原用 `panellamp`，首次打开和关闭用 `appflow`。 |
| 窗口切换器的窗口高亮 | **已关闭。** 切换器的 `HighlightWindows=false`，KWin 的 `highlightwindow` 特效仍已加载。 |
| 同级 `codex-tray` | **本机未发现使用。** 核查时无对应进程、面板实例或应用启动入口，目录里有旧源码及编译产物。 |
| `dist/desktop-enhancer-1.0.0-manjaro-x86_64.tar.xz` | **早期安装归档。** 包内没有现用的内置顶栏玻璃、`panellamp`、`appflow` 或 `extras/`。 |

### 当前使用

| 项目 | 当前状态 |
| --- | --- |
| 双屏顶栏、标题、灵动岛、四边留白、跨屏和平铺 | **已启用。** 双屏顶栏配置已切到本项目组件，`desktop-enhancer` 已加载，留白服务在运行。 |
| `panellamp`、`appflow`、`draginset`、`screenpass`、`softfocusrise`、`wallfocus` | **已加载。** 微倾、跨屏、提亮和景深受现有节能策略控制。 |
| `extras/ime` 和 `extras/menus` | **已配置。** Fcitx 在用竖排主题，状态提示模块已加载。Union 选用 `soft-popups` 及对应样式覆盖。 |
| `extras/pinshot` | **按需启动。** `Win+Shift+P` 已注册。 |
| 同级 `lx-manjaro-lyrics` | **按需启动。** 两块顶栏都有歌词组件，LX Music 的用户启动项会启动歌词服务。 |

## 使用

在应用菜单搜索「桌面增强设置」，或执行 `~/.local/bin/desktop-enhancer-settings`。调整后点击「应用」。切换分类不会丢失草稿，撤销更改可回到上一次回读的值。预览图为示意比例。

![窗口与布局](docs/settings.png)

| 页面 | 可调内容 | 生效方式 |
| --- | --- | --- |
| 窗口与布局 | 4–8 像素留白、圆角、悬浮分屏、边距修正、移屏后置前和鼠标跟随 | 留白改变会重启现有边缘服务，脚本按新配置重载。半径调整会同步活动与非活动窗口。 |
| 顶部面板 | 分屏标题、主屏消息灵动岛、KDE 全局模糊 | 顶栏组件共享文件监听。关闭灵动岛恢复 KDE 原生弹窗。 |
| 窗口动画 | 神灯、拖动微倾、跨屏接力、焦点提亮、壁纸景深 | 顶栏神灯统一处理置前、最小化和还原。其余四项受能效控制。 |
| 节能 | 电池供电、前台全屏两个独立触发条件 | 任一启用的条件满足时暂停四项自定义动画。所有触发条件解除后只恢复已勾选的动画。 |

默认间距为 6 个逻辑像素。边缘服务预留外侧空间，内屏和外屏顶部按既有面板间距补偿。KWin 原生平铺另有分区内边距，关闭悬浮分屏会停止接管分区和显示提示条，已经写入的分区间距仍由 KWin 保存。之前手动设置的其他分区值会保留。

- Meta + Shift + 左右方向键移动窗口。活动窗口被遮挡时再次检查层级，异步移动最大化窗口时短暂保留源桌面的可见性。
- Meta + 方向键使用原生平铺。分隔条只在指针接近时出现，拖动由原生窗口边缘接收。
- 标题保留双击最大化、中键关闭和滚轮切换。跨屏后分别显示各屏最近使用的窗口。
- 中键点击主屏时钟打开消息列表，有未读时左键也可打开。关闭时释放列表窗口及毛玻璃，保留系统通知模型。具体会话跳转取决于应用提供的默认动作。

## 拖动微倾、吸附和跨屏接力

在「桌面增强设置 → 窗口动画」中可分别控制「拖动微倾」和「跨屏接力」。它们沿用 `draginset` 和 `screenpass` 开关。动画只改变合成画面，指针、实际窗口位置、缩放与平铺交给 KWin。

- 横向拖动时，窗口从标题栏中心沿移动方向微倾，最大角度为 0.95°，大窗口会进一步减小幅度。停住鼠标自动回正，松开后恢复原大小。垂直拖动只微缩。短边小于 180 个逻辑像素的窗口跳过该效果。
- 本机 KWin 的「窗口行为 → 移动」取消了「仅在重叠时吸附」，即 `kwinrc` 的 `[Windows]` 组中 `SnapOnlyWhenOverlapping=false`。窗口和边缘吸附范围各保留 10 个逻辑像素，中心吸附关闭。相邻浮窗贴齐，平铺和工作区外沿保持原有留白。该系统开关也影响手动调整窗口大小。拖动微倾为原生吸附的短距离跳变提供约 75 毫秒的视觉过渡，关闭动效仍可吸附。
- 手动拖过屏幕交界时只短暂提亮，300 毫秒内来回跨界不会连续闪动。使用原有移屏快捷键时，窗口中心和尺寸一起过渡，默认用时 175 至 245 毫秒。连续反向会从上一帧继续移动。拔屏、锁屏、进入全屏特效或切换桌面时结束过渡。

## 顶栏选中动画、毛玻璃和窗口描边

分屏标题组件内的 `PanelMotion.qml` 只处理本屏顶栏的任务和背景。选中背景随活动任务滑动，跨屏失焦时淡出。鼠标悬停时，`TaskHover.qml` 在 100 毫秒内放大图标至 110%，并在底部显示主题色柔光。任务单元的大小、点击区域、徽标、进度条和缩略图仍由 Plasma 管理。

`WindowTitle.cpp` 按屏幕维护窗口切换序号，`TitleBar.qml` 在换窗时用 150 毫秒交叉淡化新旧图标和文字，纵向移动 4 个逻辑像素。同一窗口的进度、文件名和网页标题更新会直接显示。标题组件与 `libdesktop_plasma_runtime.so` 需要一起更新。

本机通过标题组件的 `[Configuration][Appearance]` 组启用内置玻璃。40 像素顶栏使用 `glassInset=2`，34 像素顶栏使用 `glassInset=1`。默认值为 −1，其他安装不会自动接管顶栏。若面板中仍有 Panel Colorizer，优先沿用原适配逻辑。回退时先按 [验证记录](docs/verification.md) 恢复面板，再回退更早的顶栏版本。

`PanelGlass.qml` 只实现本机的深色圆角背景、时钟胶囊、文字与主题图标配色、组件间距及模糊区域。编辑面板时释放自定义绑定。窗口状态从已有的分屏任务模型获取，由 Rust 排除最小化、跳过任务栏和其他屏幕的窗口。使用自定义纯色背景时，桌面状态将背景不透明度降低 18 个百分点，普通窗口沿用原值，最大化或全屏时提高 9 个百分点。两个面板各自判断，进入编辑模式时恢复原背景绑定。更新组件后需要重载 Plasma。

`PanelLens.qml` 在每块顶栏的玻璃背景上绘制随指针移动的局部高光和暗边，模拟玻璃折射。光影按面板圆角裁切，不采集桌面内容。移出后原地淡出，编辑期间卸载。图标点击、滚轮和原生悬停提示仍由原组件处理。

本机的焦点描边由 KWin 已安装的 Rounded Corners 绘制，使用主题高亮色和 165 毫秒过渡。最大化和全屏窗口不描边。这组参数保存在 `kwinrc` 的 `[Round-Corners]` 组，安装面板组件不会改写该组。

## 从任务图标展开

KWin 的 `appflow` 和原生 `scale` 属于同一组窗口开关动画。本机启用 `appflowEnabled=true` 和 `scaleEnabled=false`。可在系统设置中将窗口开关动画切回「缩放」，顶栏神灯不受影响。

顶栏在新任务完成布局后，通过原生图标任务管理器提前发布图标坐标。KWin 在合成帧之间检查位置，约 48 毫秒仍无本屏坐标时就地展开。已知位置时窗口从图标中心等比展开，默认 240 毫秒。缺少坐标、对话框或不参与窗口切换的任务默认在原位用 165 毫秒展开。关闭时窗口在原位缩至 94.5% 并在 145 毫秒内淡出。所有时长随系统动画速度调整。

启动期间最小化、拖动或切换桌面会中止过渡，锁屏、全屏和弹出菜单不参与。面板和特效各自保留回退路径，图标坐标发布不依赖特效已启用。没有新增常驻进程。

## 顶栏神灯

在「桌面增强设置 → 窗口动画 → 顶栏神灯」管理这一项。顶栏任务图标和标题栏最小化按钮使用同一条曲线。最小化向本屏任务图标收起，还原时反向展开。点击顶栏中被遮挡的普通窗口时也会展开。缺少图标位置时，最小化和还原使用本屏顶栏中央。首次打开与关闭由单独的窗口开关动画处理，普通聚焦和 Alt+Tab 不额外触发置前动画。

收起时，标题栏先进入图标，中段和底部从上到下依次收窄。还原和置前沿相同路径展开。完整动画按距离用时 200 至 250 毫秒，两次触发间隔小于 400 毫秒时用时 200 至 210 毫秒。实际速度跟随系统动画设置。中途反向时，按已用时间估算当前进度，只播放剩余行程。

设置接口保留 `magiclamp` 字段，对应 `kwinrc` 中的 `panellampEnabled`。切换时直接加载或卸载特效并核对状态。保持 KDE 原生神灯、收缩和窗口后滑关闭，避免叠加。该特效独立于四项节能动画。

下列命令适用于已完成统一版迁移、需要从当前构建目录更新顶栏神灯的桌面。先备份已安装的同名特效、两个设置程序及上述开关键。构建和测试通过后，在项目根目录运行。无需重启 Plasma。

```sh
(
    set -e
    dest="${XDG_DATA_HOME:-$HOME/.local/share}/kwin/effects/panellamp"
    mkdir -p "$dest"
    for e in panellamp magiclamp squash slideback
    do
        qdbus6 org.kde.KWin /Effects org.kde.kwin.Effects.unloadEffect "$e"
    done
    cp -R effects/panellamp/. "$dest/"
    diff -qr effects/panellamp "$dest"
    for e in magiclamp squash slideback
    do
        kwriteconfig6 --file kwinrc --group Plugins --key "${e}Enabled" --type bool false
    done
    test "$(qdbus6 org.kde.KWin /Effects org.kde.kwin.Effects.loadEffect panellamp)" = true
    kwriteconfig6 --file kwinrc --group Plugins --key panellampEnabled --type bool true
    install -m 755 build/stage/bin/desktop-enhancer build/stage/bin/desktop-enhancer-settings "$HOME/.local/bin/"
)
```

## 模块和配置

| 目录 | 职责 |
| --- | --- |
| core | Rust 配置契约、默认值和范围校验 |
| plasma | 通知及窗口选择规则、QML 面板和共享 Qt 任务模型。两个标题与灵动岛共用一个数据源，各屏独立过滤。 |
| kwin | 合并四个脚本的窗口事件。Rust 计算边距、遮挡、分隔线命中和跨桌面条件，KWin 接口操作窗口。 |
| gaps | Rust 计算每屏四边预留和重试间隔。C 适配 GTK Layer Shell、热插拔和唤醒。 |
| power 与 kwin/src/power.rs | 监听 UPower 与焦点窗口，Rust 计算允许的动画集合。只响应状态变化。 |
| effects | 保留原生 KWin JavaScript 动画和 GLSL 着色器 |
| settings | Qt Quick 设置窗口及 Rust 命令行后端 |

组件配置位于 `$XDG_CONFIG_HOME/desktop-enhancer.json`，默认在 `~/.config`。设置中心原子写入，旧快照提交会被拒绝。原生圆角、背景模糊和顶栏神灯直接读写 `kwinrc` 的相关键。请通过设置中心应用变更，手动编辑 JSON 并不会通知所有进程重新加载。

```sh
~/.local/bin/desktop-enhancer --read
systemctl --user is-active plasma-window-gaps.service plasma-plasmashell.service
qdbus6 org.kde.KWin /Scripting org.kde.kwin.Scripting.isScriptLoaded desktop-enhancer
```

## 截图贴图、输入法与菜单样式

这三项位于 `extras/`，各自安装到对应的用户目录。

| 功能 | 源码及使用说明 |
| --- | --- |
| 截图贴图 | [pinshot](extras/pinshot/README.md)，使用 Win + Shift + P 选区并置顶。 |
| 竖排候选框和输入状态提示 | [Fcitx 5 主题与模块](extras/ime/README.md)，包含「青润 · 竖排」主题及 Rime 的中英文和大写提示。 |
| KDE 右键菜单 | [Union 样式](extras/menus/overrides.css)，安装到 `~/.local/share/union/styles/soft-popups/contents/css/overrides.css`，重新打开相关应用后生效。 |

## 构建和验证

使用 Rust 2024、Cargo、CMake 3.22 及以上、Ninja、C++20、Qt 6.9 及以上的 QML / Quick / DBus、LibTaskManager、KF6 WindowSystem、GTK 3、gtk-layer-shell 和 pkg-config。集成测试另需 Python 3、dbus-python、PyGObject、dbus-run-session、qml6、qdbus6 和可运行的 KWin Wayland。使用与本机 KDE 匹配的库，升级 KDE 后如原生插件 ABI 改变需重新编译。

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
CARGO_BUILD_JOBS=3 cmake --build build --parallel 3
cmake --install build --prefix "$PWD/build/stage"
DBUS_SESSION_BUS_ADDRESS="unix:path=$PWD/build/no-bus" ctest --test-dir build -j 2 --output-on-failure
cargo fmt --all -- --check
cargo clippy --locked --target-dir build/cargo --workspace --all-targets -- -D warnings
python3 tests/wayland.py build/stage
python3 tests/switch_test.py build/stage
```

使用 Node.js 22 运行 `node --test tests/appflow.mjs tests/panellamp.mjs tests/draginset.mjs tests/screenpass.mjs`，可独立检查开关动画、顶栏神灯、拖动微倾和跨屏接力的触发条件、连续改向和中断处理。

Wayland 测试在独立双屏会话验证模拟电源变化、前台全屏、设置保存和脚本切换。安装测试使用临时用户目录和总线替身，覆盖正常回退及中途失败。离屏测试不验证真实应用的通知动作。

## 从原桌面切换和回滚

`scripts/switch.py` 只用于本机已有两套面板组件、四个旧脚本及匹配的留白服务和动画文件时进行首次迁移。普通用户运行，不能用 sudo。已迁移的桌面无需重复安装。脚本不会覆盖有差异的外部特效或服务定义。重载 Plasma 会短暂隐藏面板，内存中的通知可能丢失。

```sh
python3 scripts/switch.py --install "$PWD/build/stage"
```

备份存放在 `~/.local/state/desktop-enhancer/` 下。回滚时使用安装输出的具体备份目录作为 `--rollback` 参数。脚本恢复原组件、留白程序、脚本启用状态和项目配置，保留其他应用和面板的变更。切换后在 KDE 中自行修改的原生效果参数不会被整份旧配置覆盖。回退脚本会保留撤下的版本，只能对同一份备份执行一次。

本机首次切换记录见 [部署记录](docs/verification.md)。
