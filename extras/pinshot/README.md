# 截图贴图

KDE Wayland 下由 Win + Shift + P 或应用菜单触发。Spectacle 完成选区后，贴图固定在当前活动屏幕的右上方，不改变键盘焦点。每次启动一个独立贴图，取消截图或关闭贴图时进程退出。

- 左键拖动，在当前屏幕内移动。
- 滚轮缩放，以鼠标位置为锚点。
- 双击折叠为缩略图，再次双击恢复。
- 中键将原图交给系统剪贴板。复制后的留存由系统剪贴板设置控制。
- 右键关闭。

选区使用运行时目录下的独立临时目录，读入图片后移除。构建依赖 Qt 6 Gui、DBus、LayerShellQt、KF6 GuiAddons，运行时需要 Spectacle。

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$HOME/.local"
cmake --build build --parallel 1
cmake --install build
kbuildsycoca6 --noincremental
```
