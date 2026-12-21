import QtQuick
import "glass" as Glass

// 通过 Loader 独立加载模糊支持，插件不可用时消息列表仍能正常工作。
Item {
    id: layer
    // 消息卡片外框决定窗口坐标和圆角
    required property var surface
    // 仅在合成器支持且实际调用成功时允许半透明背景
    property bool applied: false
    // 等待展开动画结束后再启用模糊，收起时取消
    readonly property rect bounds: surface.opened && surface.reveal === 1 && surface.collapse === 0
        ? Qt.rect(surface.x, surface.y, surface.width, surface.height) : Qt.rect(0, 0, 0, 0)
    Glass.IslandGlass { id: glass }
    // 展开前和未启用过模糊的收起阶段不提交空遮罩。
    onBoundsChanged: {
        if (bounds.width > 0 && bounds.height > 0 || applied) updateBlur.restart()
        else updateBlur.stop()
    }
    Timer {
        id: updateBlur
        interval: 1
        onTriggered: layer.applied = glass.apply(layer.Window.window, layer.bounds, layer.surface.radius)
    }
}
