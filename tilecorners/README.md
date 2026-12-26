# 分屏圆角与窗口聚焦微光

`kwin4_effect_tilecorners` 基于 KDE Rounded Corners 提交 `65f568465471c6aec63d51b6520160584f81a9d6`，沿用原设置模块和 `kwinrc` 的 `[Round-Corners]`。它与 `kwin4_effect_shapecorners` 任选一个加载。两者同时加载会重复裁剪同一个窗口。

只有同屏、可见、进入 KWin 原生平铺且相邻的普通窗口才收小相接的角。支持快捷贴边的零间距和 4～8 逻辑像素的留白，另容许两像素舍入误差。相邻分区即使遇到上游默认的 `DisableRoundTile=true` 也保留圆角，内角最多 4 像素，外角随现有半径。最大化、全屏、浮动窗口及上游排除列表保留原行为。客户端已裁掉的像素无法由合成器补齐。

邻窗靠拢或移走时，相接的角在 136 毫秒内收小或复原，时长随系统动画倍率变化。中途反向从当前半径继续，重复的同一布局不会重启动画。系统动画倍率或圆角动画时长为零时直接切换。过渡只请求变化的角及邻近阴影区域重绘，复用 KWin 的绘制周期，结束后停止请求。

普通可见窗口获得焦点时，一束淡光在 420 毫秒内沿左上角、顶边和右上角掠过。颜色优先取 KDE 强调色，未指定时使用选区背景色或 Qt 高亮色。反光仅在轮廓内侧两个逻辑像素以内叠加，沿用原有圆角和描边，保留透明度与外侧阴影。切换焦点会立即清除上一扇窗口的微光。最大化、全屏、对话框、面板、弹窗和排除的窗口不参与。效果随系统动画倍率变化，关闭动画时不触发。微光只请求上边缘和两个上角重绘，停止后不再请求新帧。

## 构建与验证

准备包含上述提交的上游 Git 仓库、与当前会话匹配的 KWin 开发包、Qt 6、KF6、CMake 和 Ninja。在本项目根目录运行以下命令，两个参数分别指定上游仓库和独立的暂存目录。

```bash
tilecorners/build.sh "$upstream" "$stage"
```

脚本先检查左右、上下、四格和非对称分区的角位置、缩放、反向插值与停止条件，再导出以下文件。脚本不会加载插件或改动桌面配置。

- `share/kwin/scripts/zlx-tilecorners/` 包含本地加载器和独立特效 `contents/plugins/kwin/effects/plugins/kwin4_effect_tilecorners.so`
- `share/kwin/shaders/tilecorners.frag`
- `share/kwin/shaders/tilecorners_core.frag`

将暂存的 `share/kwin/` 内容安装到用户数据目录的 `kwin/`。先启用脚本 `zlx-tilecorners`，确认 KWin 的 `listOfEffects` 包含新插件，再停用 `kwin4_effect_shapecorners` 并启用 `kwin4_effect_tilecorners`。脚本只在当前 KWin 进程注册专用目录。它不修改全局 Qt 插件路径，也没有后台轮询。

同一会话中更新二进制时，Qt 可能仍持有旧文件映射。先备份当前插件、链接和两份着色器，在脚本的 `contents/versions/` 下为每次构建创建独立子目录并放入同名插件。卸载本地特效，逐个原子替换两份着色器，将原搜索目录中的插件入口原子切换为指向新文件的相对符号链接，再加载同一个特效 ID。回退时同样先卸载，恢复备份的着色器与插件入口，再加载。避免直接写入仍映射中的文件。

运行以下命令读取当前插件的 `innerCornerDurationMs` 和 `focusGlintDurationMs`。默认倍率下分别为 136 和 420，关闭动画时均为 0。新版插件配上一版分屏着色器时，内角仍可过渡，微光时长为 0。上一版插件配新着色器时不显示微光，查询结果只有内角时长。若只返回特效名称，请核对加载路径和版本。

```sh
qdbus6 org.kde.KWin /Effects org.kde.kwin.Effects.supportInformation kwin4_effect_tilecorners
```

KWin 的插件接口包含版本号。更新后对比 `qtplugininfo6` 给出的 IID 与当前 KWin 版本，必要时重新构建。登录时如 KWin 拒绝加载分屏插件，加载器会尝试系统圆角。打开新桌面前应在隔离会话核对两种平铺方向、最小化邻窗后的圆角恢复、跨屏、最大化和全屏。回退时先恢复系统圆角，最后撤下加载器和本地特效文件。
