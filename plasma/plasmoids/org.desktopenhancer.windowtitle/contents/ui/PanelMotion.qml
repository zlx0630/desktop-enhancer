pragma ComponentBehavior: Bound
import QtQuick
import org.kde.kirigami as Kirigami
import "../../../../../desktop-enhancer/glass" as Material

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
    // 换算到本屏任务容器坐标，和 KWin 的图标保护矩形共用同一条分界线
    readonly property int markerY: (localSurface?.markerTop ?? -1) >= 0 && taskList?.parent
        ? Math.round(taskList.y + (taskList.height - localSurface.height) / 2 + localSurface.markerTop) : -1
    // 旧面板只替换选中任务的底图。分段玻璃由每个任务自己接管状态，避免同一属性被绑定两次。
    readonly property Item focusFrame: markerY >= 0 ? null : activeTask?.children.find(
        item => item.basePrefix === "focus" && item.imagePath === "widgets/tasks") ?? null
    Binding {
        target: motion.focusFrame
        property: "opacity"
        when: !!motion.focusFrame && capsule.visible
        value: 0
        restoreMode: Binding.RestoreBindingOrValue
    }

    // 胶囊放在任务网格后面，不增加网格子项。失焦时原地淡出，首次出现直接就位。
    Material.LiquidGlass {
        id: capsule
        objectName: "taskFocusCapsule"
        parent: motion.taskList?.parent ?? motion
        z: (motion.taskList?.z ?? 0) - 1
        enabled: false
        visible: !!motion.taskList && opacity > 0
        opacity: motion.activeTask ? 1 : 0
        readonly property color accent: selectionColor(1, motion.Kirigami.Theme.highlightColor)
        // 选中状态由短线表示，滑动底片只保留本屏壁纸色的柔光。
        color: {
            if (motion.markerY >= 0) return Qt.alpha(accent, 0.17)
            if (wallpaperAccent.a > 0) return accent
            return motion.localSurface ? Qt.tint(Qt.alpha(accent, 0.38), "#16ffffff") : Qt.alpha(accent, 0.28)
        }
        outlined: false
        glint: motion.localSurface ? 0.33 + 0.48 * strain + 0.43 * pressure : 0
        radius: height / 2
        border.width: motion.localSurface ? 0 : 1
        border.color: Qt.rgba(accent.r, accent.g, accent.b, 0.32)
        readonly property rect bounds: {
            const task = motion.activeTask
            if (!task || !motion.taskList) return Qt.rect(0, 0, 0, 0)
            return Qt.rect(motion.taskList.x + task.x, motion.taskList.y + task.y + 2,
                           task.width, Math.max(0, task.height - 4))
        }
        property rect lastBounds
        // 切换时从上一帧的实际轮廓继续，快速折返不会跳回原图标。
        property rect originBounds
        property Item targetTask: null
        property real leading: 1
        property real trailing: 1
        property bool distant: false
        // 前一轮滑动尚未结束时，直接从当前轮廓用更短时长追上新焦点
        property bool rapid: false
        readonly property int leadDuration: Math.round(Kirigami.Units.shortDuration * (rapid ? 0.72 : 1.35))
        readonly property int trailDuration: Math.round(Kirigami.Units.shortDuration * (rapid ? 1.05 : 1.95))
        // 兼容既有测试与外部状态读取的汇总进度和主时长。
        readonly property real progress: (leading + trailing) * 0.5
        readonly property int slideDuration: leadDuration
        onBoundsChanged: {
            // 1. 同一任务位置微调时只更新终点，避免面板重排让动画不断重新起步。
            if (bounds.width <= 0) return
            if (targetTask === motion.activeTask) {
                lastBounds = bounds
                return
            }
            // 2. 相邻及中等跨度图标间使用液态拉丝（前缘快、后缘慢），远跨度直接就位轻展。
            const current = Qt.rect(x, y, width, height)
            const distance = Math.abs(bounds.x - current.x)
            const moving = leadDuration > 0 && opacity > 0.1 && current.width > 0
                && distance > 0 && restoredTask !== motion.activeTask
            const redirecting = slide.running
            slide.stop()
            rapid = redirecting
            distant = moving && distance > 4.5 * bounds.width
            targetTask = motion.activeTask
            originBounds = distant ? bounds : current
            lastBounds = bounds
            leading = 1
            trailing = 1
            if (moving) slide.start()
        }
        // 前缘快到、后缘缓追，形成平滑的液态拉伸并限制最大伸展宽度。
        readonly property real leadX: lastBounds.x + (originBounds.x - lastBounds.x) * (1 - leading)
        readonly property real trailX: lastBounds.x + (originBounds.x - lastBounds.x) * (1 - trailing)
        readonly property real leadW: lastBounds.width + (originBounds.width - lastBounds.width) * (1 - leading)
        readonly property real trailW: lastBounds.width + (originBounds.width - lastBounds.width) * (1 - trailing)
        readonly property real stretchRaw: Math.abs(leading - trailing) * Math.abs(lastBounds.x - originBounds.x)
        readonly property real capStretch: Math.min(stretchRaw, lastBounds.width * 0.55)
        readonly property real rawLeft: Math.min(leadX, trailX)
        readonly property real rawRight: Math.max(leadX + leadW, trailX + trailW)
        readonly property real baseWidth: lastBounds.width + (originBounds.width - lastBounds.width) * (1 - (leading + trailing) * 0.5)
        readonly property real strain: Math.min(1, capStretch / Math.max(1, lastBounds.width * 0.42))
        x: Math.min(rawLeft, rawRight - Math.min(rawRight - rawLeft, baseWidth + capStretch))
        width: Math.min(rawRight - rawLeft, baseWidth + capStretch)
        y: lastBounds.y
        height: lastBounds.height
        // 只跟随按下的那一个图标，失焦或委托卸载后不向其他任务传递压力。
        property TaskHover pressSource: null
        readonly property real pressure: motion.activeTask && pressSource?.task === motion.activeTask
            ? pressSource.pressure : 0
        /**
         * 还原通知与激活通知可能先后到达。只在这一轮展开期间匹配相同的任务
         */
        property Item restoredTask: null
        readonly property bool revealing: !!restoredTask && restoredTask === motion.activeTask
        /**
         * 从最小化还原时，选中底图从图标中心铺开
         */
        property real spread: 1
        transform: Scale {
            origin.x: capsule.width / 2
            origin.y: capsule.height / 2
            xScale: capsule.revealing ? 0.52 + 0.48 * capsule.spread
                : 1 - 0.045 * capsule.pressure - (capsule.distant ? 0.22 * (1 - capsule.leading) : 0)
            yScale: capsule.revealing ? 0.86 + 0.14 * capsule.spread
                : 1 - 0.085 * capsule.strain - 0.085 * capsule.pressure
        }
        NumberAnimation {
            id: expand
            target: capsule
            property: "spread"
            from: 0
            to: 1
            duration: Math.round(Kirigami.Units.shortDuration * 1.4)
            easing.type: Easing.OutQuint
            onFinished: capsule.restoredTask = null
        }
        // 激活先到时结束刚起步的滑动，避免底图在两个图标之间展开。
        onRevealingChanged: if (revealing && slide.running) slide.complete()
        onLeadDurationChanged: if (leadDuration <= 0 && slide.running) slide.complete()
        ParallelAnimation {
            id: slide
            NumberAnimation {
                target: capsule
                property: "leading"
                from: 0
                to: 1
                duration: capsule.leadDuration
                easing.type: Easing.OutQuint
            }
            NumberAnimation {
                target: capsule
                property: "trailing"
                from: 0
                to: 1
                duration: capsule.trailDuration
                easing.type: Easing.OutCubic
            }
        }
        Behavior on opacity {
            NumberAnimation { duration: Kirigami.Units.shortDuration; easing.type: Easing.OutCubic }
        }
        Rectangle {
            visible: motion.markerY < 0
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            // 无分段标记的面板保留原有指示点。
            width: motion.localSurface ? 4 : parent.width * 0.45
            height: motion.localSurface ? 4 : 2
            radius: height / 2
            color: motion.localSurface ? Qt.tint(capsule.accent, Qt.alpha(capsule.selectionInk, 0.33)) : capsule.accent
        }
    }

    // 每个任务保留独立的淡出进度，快速划过时不把前一个图标的放大比例传给下一个。
    Instantiator {
        active: motion.enabled && !!motion.taskList?.visible && !motion.colorizer?.editMode
        model: motion.taskList?.children ?? []
        // 列表变化会重建委托，先释放旧绑定，避免延迟销毁时覆盖同一图标的新状态。
        onObjectRemoved: (index, object) => { if (object) object.task = null }
        delegate: TaskHover {
            id: feedback
            required property var modelData
            task: modelData
            taskList: motion.taskList
            markerY: motion.markerY
            selected: motion.activeTask === task
            showingDesktop: motion.showingDesktop
            onPressedChanged: if (pressed) capsule.pressSource = feedback
            onRestored: {
                // 还原事件只关联本屏当前任务，连续切换时前一个目标立即失效。
                capsule.restoredTask = task
                expand.restart()
            }
            parent: motion.taskList?.parent ?? motion
            // 悬停和激活共用本屏色，快速切换时不闪回系统强调色。
            accent: capsule.accent
        }
    }

    // 优先复用 Rust 标题的本屏任务快照。保留旧面板的适配逻辑，允许逐屏回退。
    property Item localSurface: null
    property QtObject localWindows: null
    // Plasma 复用提示窗口。仅在真实窗口的缩略图展开时替换背景，保留预览流与关闭按钮。
    readonly property var previewWindow: {
        if (!enabled || !localSurface || !taskList?.visible) return null
        const task = taskList.children.find(item => item.toolTipOpen && (item.model?.IsWindow || item.model?.IsGroupParent))
        return task?.mainItem?.Window.window ?? null
    }
    Instantiator {
        active: !!motion.previewWindow?.visible
        delegate: PopupGlass { host: motion.previewWindow }
    }
    readonly property Item background: localSurface ?? colorizer?.panelBgItem ?? null
    readonly property var original: background?.cfg?.backgroundColor
    readonly property var windows: colorizer?.panelState
    readonly property bool adaptive: enabled && (!!localSurface || legacyActive)
    readonly property bool legacyActive: !!background?.isPanel && !!background.cfgEnabled
        && !!original?.enabled && original.sourceType === 0 && !!windows && !colorizer.editMode
    // 内置顶栏按弧面分别裁剪光影。旧版 Colorizer 仍使用一整块底图。
    Loader {
        active: motion.adaptive && !motion.localSurface
        sourceComponent: PanelLens { parent: motion.background }
    }
    /**
     * 内置弧面的染色层不透明度。给最大化窗口也保留壁纸透色，旧面板沿用原配置
     */
    readonly property real baseAlpha: localSurface ? 0.54 : (original?.alpha ?? 1)
    readonly property real targetAlpha: {
        if (!adaptive) return baseAlpha
        if (localSurface) {
            if (showingDesktop || !localWindows?.available) return 0.48
            return localWindows.expanded ? 0.59 : baseAlpha
        }
        if (showingDesktop || !windows.visibleWindows) return Math.max(0, baseAlpha - 0.18)
        if (windows.maximized || windows.fullscreenWindow) return Math.min(1, baseAlpha + 0.09)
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
