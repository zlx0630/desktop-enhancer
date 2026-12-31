# 截图贴图

KDE Wayland 下由 Win + Shift + P 或应用菜单触发。Spectacle 完成选区后，贴图固定在当前活动屏幕的右上方，不改变键盘焦点。每次启动一个独立贴图，取消截图或关闭贴图时进程退出。

- 左键拖动，在当前屏幕内移动。
- 滚轮缩放，以鼠标位置为锚点。
- 双击折叠为缩略图，再次双击恢复。
- 中键将原图交给系统剪贴板。复制后的留存由系统剪贴板设置控制。
- 右键关闭。

附加模式：
- `pinshot --clipboard`：直接将剪贴板中的图片贴图到当前活动屏幕，无需调用 Spectacle。
- `pinshot --watch`：常驻监听系统剪贴板图片变更；复制 ≥48×48 图片时在右下角弹出 3.5 秒液态玻璃轻浮窗，左键一键贴图、右键关闭、悬停暂停倒计时。空闲时零轮询。

选区使用运行时目录下的独立临时目录，读入图片后移除。构建依赖 Qt 6 Gui、DBus、LayerShellQt、KF6 GuiAddons，运行时需要 Spectacle。

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$HOME/.local"
cmake --build build --parallel 1
cmake --install build
kbuildsycoca6 --noincremental
```
