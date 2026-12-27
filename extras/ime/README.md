# Fcitx 5 竖排主题

## 流光 · 竖排

将 [zlx-glass](zlx-glass) 复制到 `~/.local/share/fcitx5/themes/`，将 `~/.config/fcitx5/conf/classicui.conf` 的 `Theme` 和 `DarkTheme` 都设为 `zlx-glass`。候选字和菜单设为 `Font="HarmonyOS Sans SC Medium, 12"` 和 `MenuFont="HarmonyOS Sans SC Medium, 12"`，托盘设为 `TrayFont="HarmonyOS Sans SC Medium, 11"`。此处使用已安装的鸿蒙黑体简体中文版，逗号前的完整名称用于匹配 Medium 字形。保留原有的竖排和快捷键配置。修改后只需重载 ClassicUI。

```sh
qdbus6 org.fcitx.Fcitx5 /controller org.fcitx.Fcitx.Controller1.ReloadAddonConfig classicui
```

主题为独立候选窗申请圆角模糊，四边各留 16 像素阴影。[KWin 特效](../../glass/optics/Optics.cpp) 识别 Wayland 输入面板和 Fcitx 的 XWayland 候选窗。候选条直接使用与 Alt+Tab 相同的本屏选中底色。取色器在发布前统一限制亮度，候选条使用白字，并在抗锯齿边缘略微加实笔画。未选中行的序号和文字共用该行的背景采样结果，避免明暗交界切开笔画。特效停用或 Qt、GTK 由应用自行绘制候选框时，保留原主题。此主题不修改输入法协议、Rime 词库或按键。

当前竖排主题在模糊区域上下各留 5 个逻辑像素。鸿蒙黑体 Medium 12 磅的实测行距约为 31 个逻辑像素。着色器据此估算行数，再按实际内容高度均分。调整字号或边距后，应在明暗交界处复测首尾两行的字色。

整行底色和文字随 Fcitx 立即切换。多行候选窗提交新画面时，特效按系统动画倍率在顶部 16 像素阴影留白内弹性展开右上液态玻璃猫耳（左右交替轻抖），一道壁纸色流光从左滑向猫耳根部并微亮内耳；双耳正下方的微光猫眼会自然眨眼，并在右上角检测到拼音或提示字时自动避让。选中行左侧以 7 像素嘿咻滚珠替代旧竖条，敲击时弹性拉伸，连续快打时短暂弹出迷你分身气泡。所有弹簧收敛后停止请求重绘，关闭系统动画时保持静止。特效不读取按键或候选内容。

[前景着色器](../../glass/optics/ink.frag) 根据 `highlight.png` 的预乘颜色识别选中条。不透明笔画盖住底色时，着色器在同一行距玻璃左边缘 16 个逻辑像素处检查选中条。普通候选字即使是纯白，也会在浅色页面上转为深色，并保留抗锯齿边缘。这个取样位置依赖竖排、整行高亮和左侧留白。调整主题边距时，需确认取样处仍在标记与序号之间。右下角的两个翻页按钮仍按图标处理。

候选窗根据 KWin 当前绘制目标的 SDR 参考白调整明暗阈值。HDR 内屏与截图的白色编码可能不同，验收时应先直接观察 Chrome 浅色和深色页面上的候选字，再切换选中行。截图只能辅助检查。

## 青润 · 竖排

Fcitx 5 ClassicUI 的独立主题，保留滚轮翻页和雾凇原有键位。候选字体使用 Resource Han Rounded CN 12。安装时将 `zlx-vertical` 目录复制到 `~/.local/share/fcitx5/themes/`，在 `classicui.conf` 中把 `Theme` 和 `DarkTheme` 设为 `zlx-vertical`，`Vertical Candidate List` 设为 `True`，`UseAccentColor` 设为 `False`。安装 Python Pillow 后可用 `python3 artwork.py` 重建底图和图标。

状态提示模块只在 Rime 生成紧凑提示时修改标签。它跳过标记为密码或敏感的输入框、存在候选或预编辑的输入框。保持 ShowInputMethodInformation 和 CompactInputMethodInformation 开启。切换到其他方案或输入法时可能显示原有的提示文字。

## 本机编译

```sh
g++ -std=c++20 -shared -Wall -Wextra -fPIC -O2 -fvisibility=hidden status.cpp \
  -o libzlxmodehint.so $(pkg-config --cflags --libs Fcitx5Core)
```

## 安装状态提示模块

从本目录运行以下命令。配置从模板生成，`Library` 使用安装后的绝对路径，末尾省略 `.so`。

```sh
library_path="$HOME/.local/lib/fcitx5/libzlxmodehint"
addon_dir="$HOME/.local/share/fcitx5/addon"
install -d "$(dirname "$library_path")" "$addon_dir"
install -m 755 libzlxmodehint.so "${library_path}.so.new"
mv -T "${library_path}.so.new" "${library_path}.so"
awk -v path="$library_path" '$0 == "Library=@LIBRARY@" { $0 = "Library=" path } 1' \
  zlxmodehint.conf.in > "$addon_dir/zlxmodehint.conf"
```

重新登录后 Fcitx 加载新版模块。

如需停用，移走 addon 目录中的 zlxmodehint.conf 并重新登录。还原主题可恢复备份中的 classicui.conf，并用以下命令重载。

```sh
qdbus6 org.fcitx.Fcitx5 /controller org.fcitx.Fcitx.Controller1.ReloadAddonConfig classicui
```
