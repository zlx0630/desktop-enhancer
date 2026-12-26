pragma ComponentBehavior: Bound
import QtQuick
import "blur" as Blur

// 仅为拥有独立窗口的玻璃背景提交圆角模糊。顶栏多段遮罩由面板统一提交。
Item {
    id: layer
    // 仅供外层材质决定明暗，关闭窗口或失去模糊支持时回退深色
    property bool applied: false
    // 宿主使用窗口逻辑坐标，排除阴影和透明留白
    property rect bounds
    // 与可见轮廓一致的圆角半径，单位为逻辑像素
    property real corner
    Blur.IslandGlass { id: blur }
    onBoundsChanged: updateBlur.restart()
    onCornerChanged: updateBlur.restart()
    Window.onWindowChanged: updateBlur.restart()

    // 合并同一轮布局信号，等待窗口创建后再提交，不跟随缩放动画逐帧更新。
    Timer {
        id: updateBlur
        interval: 1
        running: true
        onTriggered: {
            if (layer.bounds.width <= 0 && !layer.applied) return
            layer.applied = blur.apply(layer.Window.window, layer.bounds, layer.corner)
        }
    }
}
