pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Shapes
import org.kde.kirigami as Kirigami

// 复用 Plasma 的悬停信号，柔光放在胶囊和任务网格之间，不接收输入。
Shape {
    id: glow
    objectName: "taskHoverGlow"
    // 任务委托由 Plasma 提供，包含普通 Item 没有的 containsMouse、model 和 tasksRoot。
    required property var task
    required property Item taskList
    required property color accent
    enabled: false
    z: (taskList?.z ?? 0) - 0.5

    // Plasma 6.8 的徽标、进度和音量控件与应用图标同属一个任务。只缩放 iconBox 内的图标。
    readonly property Item iconBox: task?.children.find(
        child => child instanceof Loader && typeof child.adjustMargin === "function") ?? null
    readonly property Item icon: iconBox?.children.find(child => child instanceof Kirigami.Icon) ?? null
    readonly property Item frame: task?.children.find(
        child => child.imagePath === "widgets/tasks" && child.isHovered !== undefined) ?? null
    readonly property bool hovered: !!icon && !!task?.visible && !!task.containsMouse
        && !task.model?.IsStartup && !task.tasksRoot?.dragSource
    visible: !!task && opacity > 0
    opacity: hovered ? 1 : 0
    Behavior on opacity {
        enabled: Kirigami.Units.shortDuration > 0 && !glow.task?.tasksRoot?.dragSource
        NumberAnimation { duration: Kirigami.Units.shortDuration; easing.type: Easing.OutCubic }
    }
    Binding {
        target: glow.icon
        property: "scale"
        when: !!glow.icon && glow.visible
        value: 1 + 0.1 * glow.opacity
        restoreMode: Binding.RestoreBindingOrValue
    }
    // 保留原生最小化、活动及提醒底图，只替换鼠标悬停绘制。
    Binding {
        target: glow.frame
        property: "isHovered"
        when: !!glow.frame && glow.hovered
        value: false
        restoreMode: Binding.RestoreBindingOrValue
    }

    // 将径向渐变以底边为轴压成椭圆，光晕始终收在任务单元格内。
    width: Math.min(task?.width ?? 0, task?.height ?? 0)
    height: width
    x: (taskList?.x ?? 0) + (task?.x ?? 0) + ((task?.width ?? 0) - width) / 2
    y: (taskList?.y ?? 0) + (task?.y ?? 0) + (task?.height ?? 0) - height - 1
    transform: Scale { origin.y: glow.height; yScale: 0.42 }
    ShapePath {
        strokeWidth: -1
        fillGradient: RadialGradient {
            centerX: glow.width / 2
            centerY: glow.height / 2
            focalX: centerX
            focalY: centerY
            centerRadius: glow.width / 2
            GradientStop { position: 0; color: Qt.alpha(glow.accent, 0.54) }
            GradientStop { position: 0.55; color: Qt.alpha(glow.accent, 0.22) }
            GradientStop { position: 1; color: Qt.alpha(glow.accent, 0) }
        }
        PathRectangle { width: glow.width; height: glow.height }
    }
}
