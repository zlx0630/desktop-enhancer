# Fcitx 5 竖排主题

## 流光 · 竖排

将 [liquid-glass](liquid-glass) 复制到 `~/.local/share/fcitx5/themes/`，将 `~/.config/fcitx5/conf/classicui.conf` 的 `Theme` 和 `DarkTheme` 都设为 `liquid-glass`。候选字和菜单设为 `Font="HarmonyOS Sans SC Medium, 12"` 和 `MenuFont="HarmonyOS Sans SC Medium, 12"`，托盘设为 `TrayFont="HarmonyOS Sans SC Medium, 11"`。此处使用已安装的鸿蒙黑体简体中文版，逗号前的完整名称用于匹配 Medium 字形。保留原有的竖排和快捷键配置。修改后只需重载 ClassicUI。

```sh
qdbus6 org.fcitx.Fcitx5 /controller org.fcitx.Fcitx.Controller1.ReloadAddonConfig classicui
```

主题为独立候选窗申请圆角模糊，四边各留 16 像素阴影。[KWin 特效](../../glass/optics/Optics.cpp) 识别 Wayland 输入面板和 Fcitx 的 XWayland 候选窗。候选条直接使用与 Alt+Tab 相同的本屏选中底色。取色器在发布前统一限制亮度，候选条使用白字，并在抗锯齿边缘略微加实笔画。未选中行的序号和文字共用该行的背景采样结果，避免明暗交界切开笔画。特效停用或 Qt、GTK 由应用自行绘制候选框时，保留原主题。此主题不修改输入法协议、Rime 词库或按键。

当前竖排主题在模糊区域上下各留 5 个逻辑像素。鸿蒙黑体 Medium 12 磅的实测行距约为 31 个逻辑像素。着色器据此估算行数，再按实际内容高度均分。调整字号或边距后，应在明暗交界处复测首尾两行的字色。

整行底色和文字随 Fcitx 立即切换。多行候选窗更新时，玻璃猫耳在顶部 16 像素留白内展开，壁纸色流光从左滑到耳根，点亮内耳。默认速度下全程约 210 毫秒。连打不会把流光拉回起点，走完后下一次候选更新才会发出新的一道，停手后不补播。

每次更新仍会让左右耳交替轻抖、选中行左侧的 7 像素滚珠弹性拉伸，猫耳在停顿选词期间保持展开 `1.9 秒`，`1.1 秒` 时自然首次眨眼（此后每 `2.2 秒` 眨一次）。候选窗首次弹出带 `105ms OutQuint` 柔和淡入，切换候选行时通过 `CandidateRow` 信号让滚珠跨行弹性滑渡。快打时短暂弹出迷你气泡。猫眼固定占用首行文字上方 6 个逻辑像素的留白，不会盖住文字。[Rust 动画模块](../../kwin/src/ime.rs) 按系统动画倍率推进，收敛后停止请求重绘。关闭系统动画时保持静止。特效不读取按键或候选内容。

[前景着色器](../../glass/optics/ink.frag) 根据 `highlight.png` 的预乘颜色识别选中条。不透明笔画盖住底色时，着色器在同一行距玻璃左边缘 16 个逻辑像素处检查选中条。普通候选字即使是纯白，也会在浅色页面上转为深色，并保留抗锯齿边缘。这个取样位置依赖竖排、整行高亮和左侧留白。调整主题边距时，需确认取样处仍在标记与序号之间。右下角的两个翻页按钮仍按图标处理。

候选窗根据 KWin 当前绘制目标的 SDR 参考白调整明暗阈值。HDR 内屏与截图的白色编码可能不同，验收时应先直接观察 Chrome 浅色和深色页面上的候选字，再切换选中行。截图只能辅助检查。

## Shift 和 Caps Lock 提示

[状态模块](status.cpp) 在雾凇生成紧凑提示时显示「中」「EN」或「A」，约 600 毫秒后退出。开启 Caps Lock 时优先显示 A，关闭后回到当前输入模式。保持 `ShowInputMethodInformation` 和 `CompactInputMethodInformation` 开启。密码框、敏感输入框、已有候选或预编辑时跳过。模块只向当前会话的 KWin 发送模式编号，开始输入和失焦时撤销提示。

使用流光主题与新版 `enhancer_optics` 时，[状态着色器](../../glass/optics/seal.frag) 在光标旁绘制 44×44 逻辑像素的圆角玻璃（`105ms OutQuart` 微弹入场），按当前屏的壁纸取色，整枚提示共用一组背景采样。中文保持壁纸主色柔和扫光，英文偏冷银白锐利快扫，大写锁定混入暖琥珀警示调并点亮字母下方指示灯。状态模块同时兼容雾凇、小鹤、白霜、原版 Rime 与常见拼音输入法的单字模式提示。关闭动画仍保留状态文字、耳形和锁定标记。没有合成器支持、总线不可用或单行尺寸不匹配时保留 Fcitx 原生文字。

### 本机编译

```sh
g++ -std=c++20 -shared -Wall -Wextra -fPIC -O2 -fvisibility=hidden status.cpp \
  -I"$(pkg-config --variable=includedir Fcitx5Core)/../Module" \
  -o libenhancermodeseal.so $(pkg-config --cflags --libs Fcitx5Core) -Wl,-z,defs
```

### 安装状态提示模块

从本目录运行以下命令。配置从模板生成，`Library` 使用安装后的绝对路径，末尾省略 `.so`。

```sh
library_path="$HOME/.local/lib/fcitx5/libenhancermodeseal"
addon_dir="$HOME/.local/share/fcitx5/addon"
install -d "$(dirname "$library_path")" "$addon_dir"
install -m 755 libenhancermodeseal.so "${library_path}.so.new"
mv -T "${library_path}.so.new" "${library_path}.so"
awk -v path="$library_path" '$0 == "Library=@LIBRARY@" { $0 = "Library=" path } 1' \
  enhancermodeseal.conf.in > "$addon_dir/enhancermodeseal.conf"
if test -f "$addon_dir/enhancermodehint.conf"; then
  mv -n "$addon_dir/enhancermodehint.conf" "$addon_dir/enhancermodehint.conf.bak"
fi
qdbus6 org.fcitx.Fcitx5 /controller org.fcitx.Fcitx.Controller1.Refresh
qdbus6 org.fcitx.Fcitx5 /controller org.fcitx.Fcitx.Controller1.ReloadAddonConfig enhancermodeseal
```

从旧版 `enhancermodehint` 升级或首次安装时，`Refresh` 可在当前进程加载新模块。覆盖已加载的同名二进制后需重新登录。通过 `qdbus6 org.kde.KWin /Effects org.kde.kwin.Effects.supportInformation enhancer_optics` 检查 `shaderRoot` 为 `:/enhancer-optics/prism-rim-v5/`。在普通输入框切换中英文和大小写，`sealDrawCount` 应增加。快速切回中文并输入 `nihao`，应直接显示候选词。

如需停用，移走 `enhancermodeseal.conf` 并再次执行上面的 `ReloadAddonConfig enhancermodeseal`。恢复旧模块时将备份放回 `enhancermodehint.conf` 后执行 `Refresh`。

## 青润 · 竖排

Fcitx 5 ClassicUI 的独立主题，保留滚轮翻页和雾凇原有键位。候选字体使用 Resource Han Rounded CN 12。安装时将 `liquid-vertical` 目录复制到 `~/.local/share/fcitx5/themes/`，在 `classicui.conf` 中把 `Theme` 和 `DarkTheme` 设为 `liquid-vertical`，`Vertical Candidate List` 设为 `True`，`UseAccentColor` 设为 `False`。安装 Python Pillow 后可用 `python3 artwork.py` 重建底图和图标。

还原主题可恢复备份中的 classicui.conf，并用以下命令重载。

```sh
qdbus6 org.fcitx.Fcitx5 /controller org.fcitx.Fcitx.Controller1.ReloadAddonConfig classicui
```
