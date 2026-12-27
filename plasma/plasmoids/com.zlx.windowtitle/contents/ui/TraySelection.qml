pragma ComponentBehavior: Bound
import QtQuick

// 以 Plasma 的实际选中项定位，不跟随悬停。快捷键打开、反向排列和双屏各走自己的入口。
SelectionLine {
    id: link
    required property GridView grid
    required property Item panel
    required property QtObject popup
    required property QtObject backdrop
    required property int duration

    // 展开隐藏项目时 Plasma 标记整个托盘，此时改用网格旁的展开按钮。
    readonly property Item target: {
        const item = indicator?.highlightedItem
        if (!item || !popup?.visible || !grid?.visible) return null
        if (item !== indicator.parent) return item
        return grid.parent?.children.find(child => child !== grid && child.visible
            && child.arrowAnimationDuration !== undefined) ?? null
    }
    // 绑定实际布局偏移，跳过原生指示线逐帧变化的几何。
    readonly property int center: {
        if (!target?.visible || target.width <= 0 || !panel) return -1
        let x = target.width / 2
        let node = target
        while (node && node !== panel) {
            x += node.x
            node = node.parent
        }
        return node && x >= 0 && x < panel.width ? Math.round(x) : -1
    }
    // 初次直接落位，后续换页从上一帧接续。合成器独立绘制两窗之间的留白。
    property bool attached: false
    width: 18
    height: 3
    visible: attached && ready
    x: 0
    y: parent ? parent.height - height - 1 : 0
    NumberAnimation {
        id: glide
        target: link
        property: "x"
        duration: link.duration
        easing.type: Easing.OutCubic
    }
    onCenterChanged: publish.restart()
    onBackdropChanged: publish.restart()
    onPopupChanged: publish.restart()
    onDurationChanged: if (duration <= 0) glide.complete()
    Component.onCompleted: publish.restart()
    Component.onDestruction: if (attached) backdrop?.publishTrayLink?.(null, 0, 0)

    // 合并同一轮选中、可见性和父项变化，等待 Wayland 创建真实弹窗表面。
    Timer {
        id: publish
        interval: 0
        onTriggered: {
            // 1. 关闭或移除入口时清掉上一帧，防止下次从过期位置滑入。
            if (link.center < 0 || !link.parent || !link.panel || !link.popup?.visible) {
                glide.stop()
                if (link.attached) link.backdrop?.publishTrayLink?.(null, 0, 0)
                link.attached = false
                return
            }
            // 2. 面板和合成器使用同一目标和时长，动画中无需逐帧跨进程通信。
            glide.stop()
            const x = link.parent.mapFromItem(link.panel, link.center, 0).x - link.width / 2
            if (link.attached && link.duration > 0) {
                glide.to = x
                glide.start()
            } else {
                link.x = x
            }
            link.backdrop?.publishTrayLink?.(link.popup, link.center, link.attached ? link.duration : 0)
            link.attached = true
        }
    }
}
