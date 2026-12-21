pragma ComponentBehavior: Bound
import QtQuick
import org.kde.kirigami as Kirigami

Item {
    id: motion
    // 两个组件可独立装卸，编辑面板时恢复各自的原生绘制。
    required property Item taskList
    required property Item colorizer
    required property bool showingDesktop
    readonly property Item activeTask: {
        if (!enabled || showingDesktop || !taskList?.visible) return null
        for (const task of taskList.children) {
            if (task.visible && task.width > 0 && task.height > 0 && task.model?.IsActive
                    && !task.model.IsMinimized) return task
        }
        return null
    }
    // 只替换选中任务的底图，图标、进度、通知徽标和输入仍由 Plasma 处理。
    readonly property Item focusFrame: activeTask?.children.find(
        item => item.basePrefix === "focus" && item.imagePath === "widgets/tasks") ?? null
    Binding {
        target: motion.focusFrame
        property: "opacity"
        when: !!motion.focusFrame && capsule.visible
        value: 0
        restoreMode: Binding.RestoreBindingOrValue
    }

    // 胶囊放在任务网格后面，不增加网格子项。失焦时原地淡出，首次出现直接就位。
    Rectangle {
        id: capsule
        objectName: "taskFocusCapsule"
        parent: motion.taskList?.parent ?? motion
        z: (motion.taskList?.z ?? 0) - 1
        enabled: false
        visible: !!motion.taskList && opacity > 0
        opacity: motion.activeTask ? 1 : 0
        readonly property color accent: Kirigami.Theme.highlightColor
        color: Qt.rgba(accent.r, accent.g, accent.b, 0.23)
        radius: height / 2
        border.width: 1
        border.color: Qt.rgba(accent.r, accent.g, accent.b, 0.32)
        readonly property rect bounds: {
            const task = motion.activeTask
            if (!task || !motion.taskList) return Qt.rect(0, 0, 0, 0)
            return Qt.rect(motion.taskList.x + task.x, motion.taskList.y + task.y + 2,
                           task.width, Math.max(0, task.height - 4))
        }
        property rect lastBounds
        onBoundsChanged: if (bounds.width > 0) lastBounds = bounds
        x: lastBounds.x
        y: lastBounds.y
        width: lastBounds.width
        height: lastBounds.height
        Behavior on x {
            enabled: capsule.opacity > 0.1
            NumberAnimation { duration: Kirigami.Units.longDuration * 0.8; easing.type: Easing.OutCubic }
        }
        Behavior on opacity {
            NumberAnimation { duration: Kirigami.Units.shortDuration; easing.type: Easing.OutCubic }
        }
        Rectangle {
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            width: parent.width * 0.45
            height: 2
            radius: 1
            color: capsule.accent
        }
    }

    // 每个任务保留独立的淡出进度，快速划过时不把前一个图标的放大比例传给下一个。
    Instantiator {
        active: motion.enabled && !!motion.taskList?.visible && !motion.colorizer?.editMode
        model: motion.taskList?.children ?? []
        // 列表变化会重建委托，先释放旧绑定，避免延迟销毁时覆盖同一图标的新状态。
        onObjectRemoved: (index, object) => { if (object) object.task = null }
        delegate: TaskHover {
            required property var modelData
            task: modelData
            taskList: motion.taskList
            parent: motion.taskList?.parent ?? motion
            // 柔光禁用输入，强调色须从启用的面板获取，避免使用禁用态灰色。
            accent: motion.Kirigami.Theme.highlightColor
        }
    }

    // 优先复用 Rust 标题的本屏任务快照。保留旧面板的适配逻辑，允许逐屏回退。
    property Item localSurface: null
    property QtObject localWindows: null
    readonly property Item background: localSurface ?? colorizer?.panelBgItem ?? null
    readonly property var original: background?.cfg?.backgroundColor
    readonly property var windows: colorizer?.panelState
    readonly property bool adaptive: enabled && (!!localSurface || legacyActive)
    readonly property bool legacyActive: !!background?.isPanel && !!background.cfgEnabled
        && !!original?.enabled && original.sourceType === 0 && !!windows && !colorizer.editMode
    // 光影留在本屏底图内，编辑面板或停用纯色背景时一并移除。
    Loader {
        active: motion.adaptive
        sourceComponent: PanelLens { parent: motion.background }
    }
    readonly property real baseAlpha: localSurface ? 0.86 : (original?.alpha ?? 1)
    readonly property real targetAlpha: {
        if (!adaptive) return baseAlpha
        if (showingDesktop || !(localSurface ? localWindows?.available : windows.visibleWindows)) return Math.max(0, baseAlpha - 0.18)
        if (localSurface ? localWindows?.expanded : (windows.maximized || windows.fullscreenWindow)) return Math.min(1, baseAlpha + 0.09)
        return baseAlpha
    }
    // 窗口跨屏或切换桌面时可能短暂空屏，等状态稳定后再调节透明度。
    property real panelAlpha: targetAlpha
    property bool initialized: false
    onTargetAlphaChanged: settle.restart()
    Component.onCompleted: settle.restart()
    Timer {
        id: settle
        interval: 75
        onTriggered: {
            motion.panelAlpha = motion.targetAlpha
            motion.initialized = motion.adaptive
        }
    }
    Behavior on panelAlpha {
        enabled: motion.initialized && !motion.colorizer?.animatePropertyChanges
        NumberAnimation { duration: Kirigami.Units.longDuration; easing.type: Easing.InOutCubic }
    }
    // 只替换渲染副本，退出状态时还原 Colorizer 自己的背景绑定。
    states: State {
        name: "adaptiveGlass"
        when: motion.adaptive && motion.legacyActive
        PropertyChanges {
            target: motion.background
            bgColorCfg: Object.assign({}, motion.original, {alpha: motion.panelAlpha})
        }
    }
}
