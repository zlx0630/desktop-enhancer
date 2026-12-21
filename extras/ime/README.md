# 青润 · 竖排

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
