# Desktop Enhancer 架构与实现细节

本文档收录项目的完整实现说明、参数细节、迁移记录和模块机制，精简概览见 [README.md](../README.md)。

## 本机使用状态

以下状态来自本机 Plasma 配置、KWin 加载状态、用户服务和快捷键的核查。桌面配置变更后按实际状态更新。

### 已替代、已关闭或仅供归档

| 项目 | 当前状态 |
| --- | --- |
| 旧版 `window-title`、`message-island` 独立源码 | **已替代。** 两个组件仍在顶栏使用，当前安装由本项目的 `plasma/` 提供，共用 `libdesktop_plasma_runtime.so`。独立仓库保留旧源码。 |
| 旧 KWin 脚本 `fitwindowmargins`、`floatingtiles`、`raiseonscreenchange`、`followcrossscreenshortcut` | **已替代。** 四个脚本仍已安装，开关已禁用。对应功能由已加载的 `desktop-enhancer` 脚本接管。 |
| Panel Colorizer、旧版 Window Title（`org.kde.windowtitle`） | **已撤出顶栏。** 插件仍已安装。当前顶栏用 `PanelGlass.qml` 和 `org.desktopenhancer.windowtitle`。 |
| KDE 原生神灯 `magiclamp`、收缩 `squash`、窗口后滑 `slideback`、缩放开关动画 `scale` | **已关闭。** 窗口置前、最小化和还原用 `panellamp`，首次打开和关闭用 `appflow`。 |
| 窗口切换器的窗口高亮 | **已关闭。** 切换器的 `HighlightWindows=false`，KWin 的 `highlightwindow` 特效仍已加载。 |
| 同级 `codex-tray` | **本机未发现使用。** 核查时无对应进程、面板实例或应用启动入口，目录里有旧源码及编译产物。 |

### 当前使用

| 项目 | 当前状态 |
| --- | --- |
| 双屏顶栏、标题、灵动岛、四边留白、跨屏和平铺 | **已启用。** 双屏顶栏配置已切到本项目组件，`desktop-enhancer` 已加载，留白服务在运行。 |
| `panellamp`、`appflow`、`panelbloom`、`draginset`、`screenpass`、`wallfocus` | **已启用。** 微倾、跨屏和景深受节能策略控制。窗口动画中的「焦点提亮」已关闭，聚焦时保留顶栏选中和窗口边缘微光。 |
| `tabbox/enhancer_liquid_preview` | **已启用。** 主切换器 `Alt+Tab` 使用滑动高光和单窗口大图预览，`Meta+Tab` 使用缩略图网格。 |
| `extras/ime` 和 `extras/menus` | **已配置。** Fcitx 在用「流光 · 竖排」玻璃主题，状态提示模块已加载。Union 选用 `soft-popups` 及对应样式覆盖。 |
| `extras/pinshot` | **按需启动。** `Win+Shift+P` 已注册。 |
| 同级 `lx-manjaro-lyrics` | **按需连接。** LX Music 的用户启动项负责启动歌词服务，两块顶栏随服务状态建立或关闭连接。 |

## 使用

在应用菜单搜索「桌面增强设置」，或执行 `~/.local/bin/desktop-enhancer-settings`。调整后点击「应用」。切换分类不会丢失草稿，撤销更改可回到上一次回读的值。预览图为示意比例。

![窗口与布局](settings.png)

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
- 中键点击主屏时钟打开消息列表，有未读时左键也可打开。关闭时释放列表窗口及毛玻璃，保留系统通知模型。
- 点击消息岛或消息卡片正文时，优先执行通知自带的默认动作。通知已过期或没有动作时，先还原应用窗口，再尝试唤醒唯一匹配的托盘项。具体会话由应用定位。找不到目标时保留消息供阅读，右下角箭头只展开或收起正文并标记已读。

## 竖排窗口切换

`tabbox/enhancer_liquid_preview` 使用 KWin 的窗口排序、筛选和键盘操作。窗口标题仅显示在列表中，右侧预览保留窗口原貌。外框最大 1600 × 840 个逻辑像素，列表项至少 60 像素高。可用宽度不足 680 像素时上下排列，预览放不下时只显示列表。

主切换器在 `kwinrc` 的 `[TabBox]` 中使用 `LayoutName=enhancer_liquid_preview`。外层和左侧选中行复用共享玻璃。选中行使用本屏共用的深色底和浅色字。右侧预览保留窗口原色，缩略图、选中行和图标列随入场缩放同步更新保护范围。

默认速度下，切换器首次出现时用 150 毫秒轻微放大并淡入。之后切换窗口时，右侧预览尺寸保持稳定，旧画面在新画面上淡出，100 毫秒后释放。左侧高光在相邻行间滑动，跨多行跳转时直接到位。快速连按时跳过预览淡化，高光滑动缩短到 50 毫秒。松开 Alt 即释放预览和玻璃背景。关闭系统动画后，切换器直接显示最终状态。

从项目根目录构建并安装切换器及共享材质。在「系统设置 → 窗口管理 → 任务切换器」为主切换器选择「液态玻璃 · 大图预览」。原有 `liquid_vertical` 保留时，选回「竖排窗口列表」即可恢复。替代切换器与窗口高亮开关互相独立。

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --target liquid_glass --parallel 3
cmake --install build --prefix "$HOME/.local" --component window-switcher
```

KWin 分别缓存布局和共享材质。CMake 从 `metadata.json` 读取布局 ID，生成安装目录和 `contents/material/qmldir`。材质地址带有布局 ID，仍指向同一份 `LiquidGlass.qml`。请安装完整的 `window-switcher` 组件。仅复制 `main.qml` 会缺少材质入口。

同一会话内更新时，先用旧版打开一次 Alt+Tab，再用新的布局 ID 构建安装并切换样式。保持 KWin 进程不变，在白色与深灰色窗口上分别验证玻璃空白区保留背景原色，再连续切换检查选中行和预览。沿用原 ID 时，下次登录才会重新加载。重载 Plasma 只更新顶栏与消息中心。

## 拖动微倾、吸附和跨屏接力

在「桌面增强设置 → 窗口动画」中可分别控制「拖动微倾」和「跨屏接力」。它们沿用 `draginset` 和 `screenpass` 开关。动画只改变合成画面，指针、实际窗口位置、缩放与平铺交给 KWin。

- 横向拖动时，窗口从标题栏中心沿移动方向微倾，最大角度为 0.95°，大窗口会进一步减小幅度。停住鼠标自动回正，松开后恢复原大小。垂直拖动只微缩。短边小于 180 个逻辑像素的窗口跳过该效果。
- 本机 KWin 的「窗口行为 → 移动」取消了「仅在重叠时吸附」，即 `kwinrc` 的 `[Windows]` 组中 `SnapOnlyWhenOverlapping=false`。窗口和边缘吸附范围各保留 10 个逻辑像素，中心吸附关闭。相邻浮窗贴齐，平铺和工作区外沿保持原有留白。该系统开关也影响手动调整窗口大小。拖动微倾为原生吸附的短距离跳变提供约 75 毫秒的视觉过渡，关闭动效仍可吸附。
- 手动拖过屏幕交界时只短暂提亮，300 毫秒内来回跨界不会连续闪动。使用原有移屏快捷键时，窗口中心和尺寸一起过渡，默认用时 175 至 245 毫秒。连续反向会从上一帧继续移动。拔屏、锁屏、进入全屏特效或切换桌面时结束过渡。

## 顶栏选中动画、毛玻璃和窗口描边

分屏标题组件内的 `PanelMotion.qml` 只处理本屏顶栏的任务和背景。单排任务栏中，后台窗口显示一个小圆点，选中时用 100 毫秒展开为短线。多窗口分组用双点和双短线，最小化后标记变淡，未启动的固定图标没有标记。标记取本屏壁纸主色，随玻璃下方的明暗切换深浅，应用图标保留原色。启动、紧急提醒、拖动和多排布局沿用 Plasma 的标记。

选中底色随活动任务滑动，默认用时 150 毫秒，途中切换时从当前帧继续，用时缩短到 75 毫秒。鼠标悬停时，`TaskHover.qml` 在 100 毫秒内放大图标至 110%，并在底部显示主题色柔光。任务单元的大小、点击区域、徽标、进度条和缩略图仍由 Plasma 管理。

任务进入最小化状态后，图标在收起末段轻压再恢复。还原时，选中背景从该图标中心向两侧展开。反馈由本屏任务模型触发，快速反向、拖动和显示桌面会取消尚未完成的按压。

`WindowTitle.cpp` 按屏幕维护窗口切换序号，`TitleBar.qml` 在换窗时用 150 毫秒交叉淡化新旧图标和文字，纵向移动 4 个逻辑像素。同一窗口的进度、文件名和网页标题更新会直接显示。标题组件与 `libdesktop_plasma_runtime.so` 需要一起更新。

本机通过标题组件的 `[Configuration][Appearance]` 组启用内置玻璃。40 像素顶栏使用 `glassInset=2`，34 像素顶栏使用 `glassInset=1`。默认值为 −1，其他安装不会自动接管顶栏。若面板中仍有 Panel Colorizer，优先沿用原适配逻辑。回退时先按 [验证记录](verification.md) 恢复面板，再回退更早的顶栏版本。

[LiquidGlass.qml](../glass/LiquidGlass.qml) 统一控制顶栏、消息中心、窗口切换器、设置中心和歌词弹窗的底色与反光。安装后共用 `share/desktop-enhancer/glass` 下的材质。设置中心只为整个窗口申请一次模糊，关闭模糊后会加深底色。单独运行设置程序时可使用内嵌材质。歌词控件在独立的 `lx-manjaro-lyrics` 项目中维护，缺少共享组件时沿用主题色。

[PanelBackdrop.cpp](../plasma/qt/PanelBackdrop.cpp) 在壁纸或屏幕变化时，从居中裁满的本地 JPEG、PNG 或轮播图片中异步提取主色。按文件头识别格式，缩小到最长边 72 像素后按色相统计。降低灰色权重，让成片的彩色点缀参与选色。纯灰背景和零星彩色噪点保持中性。发布前根据 KDE 视图底色调整明度。Layan 深色视图中，选中块与底色的对比度目标为 2.5∶1，优先保证实色选中块与白字的对比度至少为 5∶1。切换应用不触发取色。只读属性仅发布输出名和色值，缺少有效壁纸时各控件沿用原来的主题色。

[壁纸色表](../glass/palette/Wallpaper.qml) 每个 QML 引擎只订阅一次。顶栏活动任务、弹窗指示线、日历选中日期、启动台高光、消息展开项、设置选中项、Alt+Tab 和流光输入法候选条使用同一屏的实色选中底。搜索提示、悬停和未选中的今天保留同色系的半透明提示。输入法选中项使用白字。未读提醒和错误提示保留语义色。

KDE 应用共用主屏（Plasma 屏幕 0）的选中色。副屏玻璃仍使用各自的壁纸。主屏切换或换图稳定 300 毫秒后，顶栏在后台一次写入选中色、焦点、链接和活动标题色。空闲时不轮询。标题栏和工具栏使用中性石墨灰（`#36363F`），失焦后接近窗口底色（`#32323B`）。壁纸主色用于选中项、焦点线和链接。已显示的标题栏可能要重新聚焦才刷新。自绘菜单和标题栏由应用控制。

本机只对 `Layan` 配色启用同步。[主题副本生成脚本](../extras/menus/prepare_layan.py) 接受一个不存在的输出目录，读取用户的 `Layan-Island` 和 `LayanCleanCornersSolidTitle`，生成 `plasma/desktoptheme/Layan-Island-Accent` 与 `aurorae/themes/LayanWallpaper`。生成时不会更改当前桌面。

- Plasma 副本移除固定色表。网络等共用 `widgets/viewitem.svgz` 的列表通过 `ColorScheme-Highlight` 读取主屏同步到 KDE 的选中色。悬停、选中、选中并悬停三种状态的底色不透明度分别为 42%、60%、74%。普通行保持原样。升级列表样式时替换副本中的 `widgets/viewitem.svgz`。
- Aurorae 副本通过 KSvg 的 `ColorScheme-HeaderBackground` 读取活动标题色，失焦时在原底色上叠加四分之一强度的活动色。升级标题栏样式时替换生成的 `decoration.svg`。

启用时先安装并选用两个主题副本。在 `kdeglobals` 的 `[General]` 下关闭 `accentColorFromWallpaper`，把现有 `AccentColor` 的 RGB 三元组原样写入 `DesktopEnhancerAccent`，再加载新版顶栏。该键记录上次同步值。用户手动选择其他强调色、开启 KDE 自带取色或换用其他配色时会停止同步。删除该键可关闭联动，保留当前颜色。

```sh
qdbus6 org.kde.plasmashell /DesktopEnhancer/Wallpaper org.freedesktop.DBus.Properties.Get org.desktopenhancer.Desktop.Wallpaper Colors
qdbus6 org.kde.KWin /Effects org.kde.kwin.Effects.supportInformation enhancer_optics | grep wallpaperAccents
```

[PopupGlass.qml](../plasma/plasmoids/org.desktopenhancer.windowtitle/contents/ui/PopupGlass.qml) 在日历、系统托盘、歌词弹窗和任务缩略图打开时替换背景，沿用 Plasma 的遮罩、模糊和点击区域。本机在 Layan-Island 主题的默认、`solid` 和 `translucent` 资源中停用了 `dialogs/background` 和 `widgets/tooltip` 的外侧投影。顶栏弹窗贴边时只隐藏 Plasma 在面板接缝处绘制的分隔线，保留内容分栏和布局间距。消息列表直接绘制玻璃底色和内侧反光。日历高光跟随当前页的今天、选择和键盘焦点。[DashboardGlass.qml](../plasma/plasmoids/org.desktopenhancer.windowtitle/contents/ui/DashboardGlass.qml) 让常用应用、应用列表和分类共用全屏模糊背景，仅为搜索框绘制独立玻璃底色。自适应玻璃启用时，本屏主色高光跟随原生选中项移动。关闭后释放玻璃，未识别到对应组件时保留原生背景。Union 的菜单、弹窗、对话框和提示框由单独的 CSS 关闭外侧投影，菜单在中性深色底上混入 14% 系统选中色，行高 32 像素，选中行与文件列表同色。

同一窗口只更新标题或图标时，顶栏直接读取当前行。焦点、布局或屏幕变化时重新选窗。同一轮通知按桌面标识和应用名复用图标匹配结果，点击仍按最新窗口列表定位。

主屏时钟中键可打开消息列表，有未读时也可左键打开。`MessageCenter.qml` 只在弹窗外层申请背景模糊。消息卡片、计数和「全部已读」按钮复用无描边玻璃，在弹窗内部叠加柔光。点右下角箭头可展开正文并标记该条已读，点击「全部已读」后保留 KDE 的通知历史。

`PanelGlass.qml` 为启动器、标题、时钟、任务组和歌词分别绘制玻璃背景。右侧系统托盘、折叠箭头和相邻的显示桌面按钮共用一段，宽度跟随原生组件变化。每屏共用一份圆角模糊遮罩。折射生效时，顶栏通过共享材质的 `curveOpacity` 调整中性渐变的强度，让深浅壁纸上都能看清各段轮廓。弹窗保留原有的透明度。`PanelBackdrop.cpp` 只在本屏顶栏窗口观察指针进出和移动，让柔光在图标之间连续移动。悬停、点击和滚轮事件仍交给原生组件处理。更新时将 `libwindowtitle.so` 和顶栏 QML 一起安装。

顶栏标题和时钟跟随桌面常规字体的家族，使用 Medium 500 字形与 Qt 原生文字渲染。标题沿用组件设置的字号。单行数字时钟保留秒数，时分、星期、秒数在 40 像素顶栏上分别使用 18、15、14 像素，在 34 像素顶栏上分别使用 16、14、13 像素。星期和秒数稍淡，时分和秒数使用等宽数字。空间不足或时间格式不匹配时保留原生时间标签。玻璃仍按段切换字色。

消息岛、消息列表、调节提示与主窗口切换器共用 [GlassText.qml](../glass/GlassText.qml)，同样从 Qt 读取桌面字体家族，使用 Medium 500 和原生文字渲染。安装时，CMake 将同一份字体组件放进切换器的材质目录，避免正在运行的 KWin 在已缓存的共享目录中找不到新组件。顶栏插件在 Plasma 进程中为后续创建的日历和托盘等界面启用原生文字渲染，这些组件沿用桌面字体和各自的标题层级。在 KDE 字体设置中可将常规字体设为 HarmonyOS Sans SC Medium，等宽字体单独配置。

标题切换时，玻璃边缘、文字可见区域与模糊遮罩一起伸缩，默认用时 150 毫秒。连续切换从当前帧继续。任务组和托盘的背景直接跟随原生位置变化。本屏没有任务或固定图标时，任务组的玻璃、模糊遮罩和两侧边距一起收起，首个图标出现时自动恢复。窄屏上通知和调节提示只借用标题与时钟之间的空隙，预览不足 212 像素时隐藏时间戳，为正文留出空间。

窗口状态从已有的分屏任务模型获取，由 Rust 排除最小化、跳过任务栏和其他屏幕的窗口。实时折射生效时，各段透出系统模糊的背景，字色随所在位置的明暗切换。回退时，两个屏幕分别按桌面、普通窗口和最大化状态使用 48%、54% 和 59% 的中性遮光。旧版 Colorizer 的纯色底图仍按原值减 18 个百分点、保持原值或加 9 个百分点。编辑面板时恢复原背景绑定。

将 `effects/panelbloom` 安装到 `~/.local/share/kwin/effects/panelbloom`，在 KWin 桌面特效中启用「顶栏弹窗展开」并重载新版顶栏。日历和系统托盘从本屏点击位置下方展开，默认用时 170 毫秒，关闭时用 120 毫秒缩回原处。起始尺寸至少为原来的 92%，底边最多移动 36 个逻辑像素。开合时玻璃按变换后的位置采样，文字和图标沿用原纹理，关闭时只复用弹窗轮廓。特效信息中的 `popupMotionDraws` 和 `popupExitDraws` 记录参与自适应绘制的开合帧。指针不在对应顶栏时，取弹窗上沿中央。两个面板各自记录原点，系统动画倍率为零时直接显示。

`PanelGlass.qml` 只对时钟和系统托盘的 `AppletPopup` 暂停原生滑动，避免两套动画同时裁切弹窗。若 Plasma 升级后无法定位该对象，保留原生滑动。单独停用 `panelbloom` 时，这两个弹窗使用系统可用的淡入淡出。编辑或移除玻璃组件时恢复原生动画绑定。通知、右键菜单和应用窗口保留各自的特效。

`ClockMeter.qml` 在主屏时钟上临时显示系统音量、静音或屏幕亮度，最后一次调节后停留 1.3 秒。消息已展开时，图标、百分比和进度条临时替换右侧时间或条数，正文保持原来的宽度和滚动位置。消息收放中、没有时间栏、编辑面板、活动任务全屏及多屏亮度合并显示时保留原生提示。它通过同一进程内的 `PanelOsd` 接收 Plasma 提示，不注册快捷键，也不写入音量和亮度。部署时一并更新标题和消息岛的 QML。

未读时钟、消息计数、未读标记、「全部已读」按钮和调节进度条共用本屏壁纸主色。小面积标记和进度条提亮，音量超过 100% 时保留橙色警示。壁纸颜色未就绪时使用系统选中色。

时钟、消息预览和调节提示共用中段的玻璃背景。消息按内容向左展开，原时钟淡出，模糊区域跟随胶囊，右侧任务图标保持原位。消息岛收放、消息列表入场和调节提示跟随系统动画速度。消息岛默认用 150 毫秒展开，途中折返时缩短到 75 毫秒。长消息的阅读速度和调节提示的停留时间独立计时。歌词隐藏时托盘前的 23 像素边距随之收起。

短消息保持静止。正文超宽时，消息岛展开后停留 1 秒，正文逐渐加速到每秒约 48 个逻辑像素，临近末尾减速，停留至少 1.6 秒后收起。全程只滚动一次，即使超过 20 秒也会读到末尾。图标、发送人和时间或条数保持固定。悬停会暂停滚动并显示可手动滚动的全文，移开后从原处继续。新消息立即替换旧预览，正文从头淡入。系统关闭动画时，超宽正文静态显示省略号。

切换任务时，选中底色沿移动方向拉伸，最大宽度为目标宽度的 1.34 倍。快速折返时从当前轮廓继续，大跨度切换则在目标位置展开。按压反馈复用 Plasma 的点击处理器，系统关闭动画时直接就位。

可选的 [KWin 折射特效](../glass/optics/Optics.cpp) 采样玻璃下方经过系统模糊的实际画面，包含壁纸和被遮挡的窗口。[边缘着色器](../glass/optics/lens.frag) 在顶栏、输入法候选窗和其他弹窗边缘分别使用 5、6.5 和 8 个逻辑像素的折射带，通常向内位移最多为带宽的 40%。[顶栏遮罩](../plasma/src/window/mod.rs) 按像素中心计算圆角，向内收 0.45 个逻辑像素。合成器在圆角处向内取样约 3 个逻辑像素，沿外缘用一个设备像素过渡，避免整数遮罩露出阶梯。实时背景和顶栏的[壁纸回退](../glass/liquid.frag)都使用取样原色，不向左边和上边叠加白光。玻璃弧边沿法线带棱镜微色散（`±2.8 * edge²` 逻辑像素，Rime 模式印章保持单次采样），叠加按 HDR 参考白归一化的曲面菲涅尔亮边，顶栏分段下沿轻微混入下方模糊背景色温。活动窗口跨越双屏交界时，两侧屏幕边缘同步闪过 `420ms` 过门光缝（`portalDrawCount`）。热切换后可用下方的特效信息命令检查 `shaderRoot` 是否为 `:/enhancer-optics/prism-rim-v5/`。本机在 `kwinrc` 的 `[Effect-blur]` 中使用 `BlurStrength=6`、`NoiseStrength=0` 和 `Saturation=100`。最后一项让所有请求 KWin 模糊的窗口保留底图原有的饱和度。

[前景着色器](../glass/optics/ink.frag) 复用同一份底图，按局部明暗调整浅色文字和单色符号。每次绘制按合成目标的参考白换算亮度阈值，避免 HDR 屏幕上的浅色区域保留白字。顶栏按玻璃分段，在每段本帧有效区域的中线上均匀取五点，使用平均背景色决定整段字色。局部更新会补齐相交段的重绘范围，空闲时没有额外刷新。[文字布局](../glass/TextAreas.h) 让日历标题、日期、列表标签和单色符号分别按本区域中线三点的平均底色选择字色。Plasma 和桌面增强设置只在布局变化时向 KWin 定向提交可见矩形，不传文字内容。Alt+Tab 直接读取本进程的 Qt 布局。每窗最多 160 个区域，超出范围或缺少布局时沿用局部判断。通过 `textAreaCount` 查看合成器缓存的区域总数。高亮上的文字保留实色选中项配色，深色笔画沿用原始抗锯齿覆盖率，不再额外加粗。同步安装 `libwindowtitle.so`、`desktop-enhancer-settings` 和 KWin 特效。

顶栏在自适应生效时撤下文字底影。深色字从同一行的弧面留白中分离出原始笔画覆盖率，避免浅色字边叠在渐变底色上。标题和任务的图标、托盘应用图标、消息列表图标列、切换器图标和窗口画面通过布局区域排除。顶栏按屏幕发送图标位置，布局变化后合并更新。相邻托盘应用合并为一个保护区，每屏最多处理 32 个区域，系统符号继续跟随背景明暗。Fcitx 独立候选窗通过[流光主题](../extras/ime/README.md)接入同一特效。

原生文字开启横向 RGB 或 BGR 抗锯齿时，着色器在自动换色前识别子像素边缘，用中间通道还原笔画覆盖率。启动台按 `DashboardGlass.qml` 的黑色蒙层（`#91`）和 Plasma 的透明度（`0.737`）判断，搜索框和顶栏还会核对同一行相邻像素。Fcitx 通过流光主题的行首留白区分选中底色和笔画。处理只作用于玻璃表面，保留系统字体设置。调整蒙层或主题后，用相同字号对照灰度和 RGB 模式，检查明暗背景上的字边、应用图标和候选框选中条。

取样留在 GPU，按已有重绘区域更新，空闲时不请求新帧。顶栏和弹窗在宽、高各减半的底图上采样，全屏启动器仅在宽、高各为八分之一的底图上判断明暗。仅处理采用 sRGB 或 Gamma 2.2 传递函数的合成目标。跨屏、超出尺寸限制或重绘区域过于复杂时跳过处理。`scratchBytes` 只统计两块 RGBA8 背景纹理的字节数，不含 KWin 的离屏前景和驱动缓存。

验证时先让顶栏标题和时钟横跨明暗渐变，确认每段内部没有黑白混排。再让托盘弹窗同时覆盖浅色和深色窗口区域，直接观察标题、列表和鼠标悬停项。浅底应显示深字，深底应保留浅字。让托盘应用退出、重开或换位，确认应用图标保持原色，系统符号仍随背景变化。可用 `trayRegionCount` 核对各屏合并后的保护区总数。在浅色和深色背景上分别悬停单窗口和多窗口任务，确认标题及关闭按钮随背景变色，缩略图中的白色页面、浅灰区和彩色内容保持原色。另检查启动台、Alt+Tab 和输入法选中行。HDR 屏幕应以直接观察为准，截图可能使用不同的参考白。

首次成功绘制后，特效持有会话总线名称 `org.desktopenhancer.Desktop.Optics`。共享材质撤去固定底色。玻璃效果独立于四项动画的节能设置。切换供电方式或电源服务不可用时，保留折射、自适应字色和顶栏悬停柔光。锁屏、全屏特效以及缺少原生模糊时跳过折射。卸载特效时释放该名称和采样纹理，回退到中性遮光与浅字。没有此特效时，顶栏仍可用 [liquid.frag](../glass/liquid.frag) 折射本地 JPEG 壁纸顶端的 48 个逻辑像素。消息和切换器沿用系统模糊。安装时同步更新共享材质目录及其 `state` 子目录、面板组件和 `libdesktop_plasma_runtime.so`。

按本机 KWin 开发库版本用 `-DDESKTOP_BUILD_OPTICS=ON` 配置 CMake。单独构建 `enhancer_optics` 和 `opticsloader` 两个目标，用 `--component optics` 安装到用户前缀。加载器位于 `share/kwin/scripts/enhancer-optics`。启用时将 `kwinrc` 的 `[Plugins]` 下 `enhancer-opticsEnabled` 和 `enhancer_opticsEnabled` 设为 `true`。前者允许用户脚本注册插件目录，后者启用折射。KWin 升级后需核对 ABI 并重新构建。可通过 `qdbus6 org.kde.KWin /Effects org.kde.kwin.Effects.supportInformation enhancer_optics` 核对着色器和绘制计数。输入法动效启用后，`imeEngine` 应为 `rust`，首次绘制后 `shaderReady` 应为 `true`。

### 窗口叠页与分屏交点

最大化窗口的上沿在同屏顶栏各段之间平滑抬起。换窗和神灯动画期间，弧线逐帧读取同屏已合成的窗口上沿，浮窗和菜单仍可遮挡弧线。横向滑动虚拟桌面时，弧线只跟随两侧可见的最大化窗口，桌面间隙保持透明。消息岛展开时，弧线随空隙变窄而降低，空间不足时收平。该效果不改变窗口位置和点击区域。

[玻璃特效](../glass/optics/WindowEdges.cpp) 在底部 4 到 8 个逻辑像素的留白中，最多显示后面两扇最大化窗口的页边，分别取色自应用图标。默认 6 像素留白里，近页占 3 像素，远页占 2 像素，最后 1 像素保留壁纸。换窗过渡默认 150 毫秒。最小化的窗口不占层数，全屏时隐藏页边。

页边按屏幕独立绘制，不要求前台窗口同步重绘。遇到上层窗口时先画页边，让浮窗正常遮挡。没有上层窗口时在屏幕合成结束前画完。

特效信息中的 `headerDrawCount` 记录弧形上沿绘制次数，`pageCount` 是各屏页边层数之和，`pageDrawCount` 记录页边绘制次数，`independentPageDraws` 记录其中无需前台窗口参与的次数。底部仅按受损区间补画，换窗时仍覆盖完整页边。对同一段时间内的 `pagePixels` 和 `pageFullPixels` 分别取增量，可比较实际提交的逻辑面积和整条重画的面积。它们不代表 GPU 耗时。启用上述构建选项后，可构建 `tst_windowedges` 目标并在构建目录运行 `ctest -R '^window_edges$' --output-on-failure`，检查双屏上沿、消息岛避让、托盘接缝、局部重绘和连续换窗。

相邻分屏沿共同边的内侧保留两像素柔光。焦点切换时，微光从原窗口收拢，在目标窗口展开。拖动浮窗靠近同屏邻窗时，仅相对的圆角随距离收拢，松手后恢复，不改变窗口的实际边界。

本机使用 [Rounded Corners 的本地分屏版本](../tilecorners/README.md)，与系统版互斥加载。外侧和普通窗口沿用设置中心的半径。当前外角为 12 像素，原生平铺的普通接缝内角为 4 像素。三窗 T 形交点的两个内角展开到 16 像素，四窗十字交点的四个内角展开到 20 像素，露出四角星形的壁纸。焦点描边使用主题高亮色和 165 毫秒过渡，最大化和全屏窗口不描边。本机在 `kwinrc` 的 `[Round-Corners]` 组设定 `UseNativeDecorationShadows=false`、`ActiveShadowAlpha=0` 和 `InactiveShadowAlpha=0`，关闭普通窗口在前台和后台的外侧投影。应用在内容区自行绘制的阴影不受这三个设置控制。插件与 KWin 版本配套，单独构建和安装。

相邻内角默认在 136 毫秒内过渡到新的半径。普通窗口获得焦点时，系统强调色的微光沿两个上角和顶边掠过，420 毫秒后消失。最大化、全屏和临时子窗跳过微光。指针进入分隔线时，`Tiles.qml` 将中间的圆点沿接缝展开为 42 像素的提示条，拖动区域保持不变。

### 托盘、显示桌面和虚拟桌面

打开音量、网络或隐藏项时，选中短线下方的玻璃与弹窗相连。切换入口时两者一起滑动。各屏按自己的面板高度和弹窗位置计算，日历和右键菜单保持原样。

「显示桌面」使用 KDE 原生动画 `eyeonscreen`。

切换虚拟桌面时，`desktopdots` 在对应屏幕下方显示一排圆点，每个桌面对应一个点。当前桌面的圆点稍大并显示为白色。连续切换时，提示会保留到最后一次切换后的 600 毫秒。总览中不重复展示。

构建时添加 `-DDESKTOP_BUILD_OPTICS=ON`，一起安装顶栏、`enhancer-optics` 加载器和 `enhancer_optics`。在 `kwinrc` 的 `[Plugins]` 组启用这两个 KWin 模块以及 `desktopdots`。虚拟桌面提示只启用一套，使用圆点时关闭 `desktopchangeosd`。

## 从任务图标展开

KWin 的 `appflow` 和原生 `scale` 属于同一组窗口开关动画。本机启用 `appflowEnabled=true` 和 `scaleEnabled=false`。可在系统设置中将窗口开关动画切回「缩放」，顶栏神灯不受影响。

顶栏在新任务完成布局后，通过原生图标任务管理器提前发布图标坐标。KWin 在合成帧之间检查位置，约 36 毫秒仍无本屏坐标时就地展开。已知位置时窗口从图标中心等比展开，默认 175 毫秒。缺少坐标、对话框或不参与窗口切换的任务默认在原位用 135 毫秒展开。关闭时窗口在原位缩至 94.5% 并在 125 毫秒内淡出。所有时长随系统动画速度调整。

启动期间最小化、拖动或切换桌面会中止过渡，锁屏、全屏和弹出菜单不参与。面板和特效各自保留回退路径，图标坐标发布不依赖特效已启用。没有新增常驻进程。

## 顶栏神灯

在「桌面增强设置 → 窗口动画 → 顶栏神灯」管理这一项。顶栏任务图标和标题栏最小化按钮使用同一条曲线。最小化向本屏任务图标收起，还原时反向展开。点击顶栏中被遮挡的普通窗口时也会展开。缺少图标位置时，最小化和还原使用本屏顶栏中央。首次打开与关闭由单独的窗口开关动画处理，普通聚焦和 Alt+Tab 不额外触发置前动画。

收起时，标题栏先进入图标，中段和底部从上到下依次收窄。还原和置前沿相同路径展开。完整动画按距离用时 200 至 250 毫秒，两次触发间隔小于 400 毫秒时，后续完整行程缩短至 140 至 160 毫秒。实际速度跟随系统动画设置。中途反向时，按已用时间估算当前进度，只播放剩余行程。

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
| kwin | 合并四个脚本的窗口事件。Rust 计算边距、遮挡、分隔线命中和跨桌面条件，KWin 接口操作窗口。[输入法动画](../kwin/src/ime.rs) 通过同一静态库向折射特效提供猫耳、流光、眨眼和滚珠的逐帧参数。 |
| gaps | Rust 计算每屏四边预留和重试间隔。C 适配 GTK Layer Shell、热插拔和唤醒。 |
| power/DesktopPower.cpp 与 kwin/src/power.rs | 监听 UPower 与焦点窗口，Rust 计算允许的动画集合。只响应状态变化。 |
| effects | 保留原生 KWin JavaScript 动画和 GLSL 着色器 |
| settings | Qt Quick 设置窗口及 Rust 命令行后端 |

组件配置位于 `$XDG_CONFIG_HOME/desktop-enhancer.json`，默认在 `~/.config`。设置中心原子写入，旧快照提交会被拒绝。原生圆角、背景模糊和顶栏神灯直接读写 `kwinrc` 的相关键。请通过设置中心应用变更，手动编辑 JSON 并不会通知所有进程重新加载。

```sh
~/.local/bin/desktop-enhancer --read
systemctl --user is-active plasma-window-gaps.service plasma-plasmashell.service
qdbus6 org.kde.KWin /Scripting org.kde.kwin.Scripting.isScriptLoaded desktop-enhancer
```

## Legion 三档 CPU 策略

[独立系统服务](../power/src/main.rs) 适用于 Legion R9000P ARX8、`amd-pstate-epp` 和 `power-profiles-daemon`。Rust 工作区构建包含它，桌面插件安装不会启用它。构建需要系统的 libdbus-1 开发文件和 pkg-config。平台模式及调速器由原生服务控制，KWin 无需加载调频代码。

| KDE 档位 | 固件模式 | 上限 | EPP |
| --- | --- | --- | --- |
| 省电 | low-power | 3.6 GHz | balance_power |
| 平衡 | balanced 或 balanced-performance | 4.2 GHz | balance_performance |
| 性能 | performance | 各策略的 cpuinfo_max_freq | performance |

三档都允许 Boost，实际频率受负载、供电和温度限制。系统服务监听桌面档位、Fn+Q 产生的固件通知、UPower 供电切换、电源服务重新注册和唤醒。事件合并 80 毫秒后重新读取档位。桌面和固件不一致时暂停写入，未知固件档位不映射。按策略只写差异并回读，延迟覆盖时有限重试，空闲时阻塞等待。持续失败会写入系统日志，下一次事件重新检查。

在仓库根目录首次安装，已有同名安装时保留原文件。安装前的 Boost、频率上限和 EPP 存在 `/var/lib/legion-power-profiles/before`，启用失败时尝试按快照回退。

```bash
cargo test --locked -p legion-power-profiles
cargo build --release --locked -p legion-power-profiles --target-dir target
bin=target/release/legion-power-profiles
unit=power/legion-power-profiles.service
sudo bash power/install.sh install "$bin" "$unit" "$(sha256sum "$bin" | cut -d' ' -f1)" "$(sha256sum "$unit" | cut -d' ' -f1)"
```

切档后用以下命令检查档位、全部在线策略及最近一次处理结果。只读检查遇到差异返回非零状态。

```bash
powerprofilesctl get
cat /sys/firmware/acpi/platform_profile
/usr/local/sbin/legion-power-profiles --check
journalctl -b -u legion-power-profiles.service -n 10 --no-pager
```

在仓库根目录运行 `sudo bash power/install.sh remove` 会停用服务、解除自定义频率上限并重启 power-profiles-daemon，让原生服务恢复当前档位的策略。卸载会删除安装快照，之前手动设置的限频不会保留。

## 截图贴图、输入法与菜单样式

这三项位于 `extras/`，各自安装到对应的用户目录。

| 功能 | 源码及使用说明 |
| --- | --- |
| 截图贴图 | [pinshot](../extras/pinshot/README.md)，使用 Win + Shift + P 选区并置顶。 |
| 竖排候选框和输入状态提示 | [Fcitx 5 主题与模块](../extras/ime/README.md)，包含「流光 · 竖排」和原「青润 · 竖排」主题及 Rime 的中英文和大写提示。 |
| KDE 右键菜单 | [Union 样式](../extras/menus/overrides.css)，安装到 `~/.local/share/union/styles/soft-popups/contents/css/overrides.css`，重新打开相关应用后生效。 |

## 构建和验证

使用 Rust 2024、Cargo、CMake 3.22 及以上、Ninja、C++20、Qt 6.9 及以上的 QML / Quick / DBus / ShaderTools、LibTaskManager、KWayland、KF6 WindowSystem、KF6 Config、GTK 3、gtk-layer-shell 和 pkg-config。集成测试另需 Python 3、dbus-python、PyGObject、dbus-run-session、qml6、qdbus6 和可运行的 KWin Wayland。使用与本机 KDE 匹配的库，升级 KDE 后如原生插件 ABI 改变需重新编译。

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

使用 Node.js 22 运行 `node --test tests/*.mjs`，可独立检查开关动画、顶栏弹窗、顶栏神灯、拖动微倾和跨屏接力的触发条件、连续改向和中断处理。

Wayland 测试在独立双屏会话验证模拟电源变化、前台全屏、设置保存和脚本切换。安装测试使用临时用户目录和总线替身，覆盖正常回退及中途失败。离屏测试不验证真实应用的通知动作。

## 从原桌面切换和回滚

`scripts/switch.py` 只用于本机已有两套面板组件、四个旧脚本及匹配的留白服务和动画文件时进行首次迁移。普通用户运行，不能用 sudo。已迁移的桌面无需重复安装。脚本不会覆盖有差异的外部特效或服务定义。重载 Plasma 会短暂隐藏面板，内存中的通知可能丢失。

```sh
python3 scripts/switch.py --install "$PWD/build/stage"
```

备份存放在 `~/.local/state/desktop-enhancer/` 下。回滚时使用安装输出的具体备份目录作为 `--rollback` 参数。脚本恢复原组件、留白程序、脚本启用状态和项目配置，保留其他应用和面板的变更。切换后在 KDE 中自行修改的原生效果参数不会被整份旧配置覆盖。回退脚本会保留撤下的版本，只能对同一份备份执行一次。

本机首次切换记录见 [部署记录](verification.md)。
