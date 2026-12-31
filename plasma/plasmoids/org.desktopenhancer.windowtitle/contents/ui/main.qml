pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import org.kde.plasma.plasmoid
import org.kde.plasma.core as PlasmaCore
import org.kde.activities as Activities
import org.kde.kwindowsystem as KWinSystem
import "core" as Core

PlasmoidItem {
    id: root
    // 关闭时释放面板空间，保留编辑模式下的组件入口和所有手势配置。
    readonly property bool editing: Plasmoid.containment.corona?.editMode ?? false
    Plasmoid.status: titleModel.enabled || editing ? PlasmaCore.Types.ActiveStatus : PlasmaCore.Types.HiddenStatus
    preferredRepresentation: fullRepresentation
    readonly property var cfg: Plasmoid.configuration
    Activities.ActivityInfo { id: activity; activityId: ":current" }

    // 以当前面板为边界，另一屏的任务、窗口状态和主题组件均不参与计算。
    readonly property Item grid: {
        let item = root.parent
        while (item && !(item instanceof GridLayout)) item = item.parent
        return item
    }
    readonly property Item taskManager: grid?.children.find(
        child => child.applet?.plasmoid?.pluginName === "org.kde.plasma.icontasks")?.applet ?? null
    readonly property Item colorizer: grid?.children.find(
        child => child.applet?.plasmoid?.pluginName === "luisbocanegra.panel.colorizer")?.applet ?? null

    // 只在显式启用的顶栏接管背景，独立安装的标题组件及旧 Colorizer 面板不受影响。
    readonly property Item panelRoot: {
        let item = root.grid
        while (item && !item.hasOwnProperty("floating")) item = item.parent
        return item
    }
    Loader {
        id: glass
        active: root.cfg.glassInset >= 0 && !root.colorizer && !!root.grid && !!root.panelRoot
            && Plasmoid.location === PlasmaCore.Types.TopEdge
        sourceComponent: PanelGlass {
            grid: root.grid
            panel: root.panelRoot
            title: titleModel
            titleIconWidth: bar.iconSize > 0 && bar.iconSource ? bar.height : 0
            inset: root.cfg.glassInset
            enabled: motion.enabled
            alpha: motion.panelAlpha
            backdrop: Core.PanelBackdrop {
                panel: root.Window.window
                enabled: motion.enabled && root.GraphicsInfo.api !== GraphicsInfo.Software
            }
        }
    }
    // 只有主屏顶栏负责调节提示。编辑面板、全屏应用遮住时钟时交回系统。
    Loader {
        active: Plasmoid.containment.screen === 0 && !!glass.item?.ready
            && !!glass.item?.clockItem && !motion.activeTask?.model?.IsFullScreen
        sourceComponent: ClockMeter {
            anchorItem: glass.item?.clockItem ?? null
            margin: root.cfg.glassInset === 2 ? 14 : 12
        }
    }

    PanelMotion {
        id: motion
        enabled: !root.editing && Plasmoid.formFactor === PlasmaCore.Types.Horizontal
        taskList: root.taskManager?.taskList ?? null
        colorizer: root.colorizer
        localSurface: glass.item?.ready ? glass.item.surface : null
        localWindows: titleModel
        showingDesktop: KWinSystem.KWindowSystem.showingDesktop
        // 新建任务的原生定位有延迟，等本轮布局完成就先发一次本屏坐标。
        onActiveTaskChanged: if (activeTask) Qt.callLater(root.publishActiveIcon)
    }

    /**
     * 用任务管理器自己的坐标转换与发布接口定位窗口，保留原生后续布局修正。
     */
    function publishActiveIcon(): void {
        // 1. 延迟执行时重新取当前任务，避免关闭或跨屏后发布旧图标的位置。
        const task = motion.activeTask
        const manager = root.taskManager
        if (!task || !manager?.tasksModel?.requestPublishDelegateGeometry || !manager.backend?.globalRect
                || !task.modelIndex || task.model?.IsLauncher || task.model?.IsStartup) return

        // 2. 只发布任务单元的矩形，悬停时子图标的缩放不改变启动和最小化的锚点。
        const rect = manager.backend.globalRect(task)
        if (rect.width > 0 && rect.height > 0)
            manager.tasksModel.requestPublishDelegateGeometry(task.modelIndex(), rect, task)
    }

    Connections {
        target: motion.activeTask
        ignoreUnknownSignals: true
        // 已固定的启动器变成窗口、同组新增窗口时，活动任务对象可能保持不变。
        function onIsWindowChanged() { Qt.callLater(root.publishActiveIcon) }
        function onChildCountChanged() { Qt.callLater(root.publishActiveIcon) }
    }

    Core.WindowTitle {
        id: titleModel
        glassEnabled: glass.active
        screenRect: root.screenGeometry
    }

    TitleBar {
        id: bar
        visible: titleModel.enabled || root.editing
        enabled: titleModel.enabled
        anchors.fill: parent
        caption: titleModel.available ? titleModel.caption : activity.name
        exposedWidth: {
            // 只裁剪左段尚未铺到底色的文字，不改变面板布局、手势区域或图标发布坐标。
            const surface = motion.localSurface
            if (!surface?.titleMoving) return width
            const left = mapToItem(surface, 0, 0).x
            const edge = surface.titleRight
            if (left >= edge) return width
            return Math.min(width, Math.max(0, edge - left - 8))
        }
        windowRevision: titleModel.windowRevision
        taskProgress: titleModel.taskProgress
        taskProgressOwn: titleModel.taskProgressOwn
        iconSource: titleModel.available ? titleModel.icon : activity.icon
        iconSize: root.cfg.customSize
        fontSize: root.cfg.fontSize
        onGesture: action => titleModel.trigger(action)
        allowClose: root.cfg.closeAllowed
        allowMaximize: root.cfg.maxminAllowed
        allowWheel: root.cfg.scrollAllowed
    }

    Layout.minimumWidth: titleModel.enabled || editing ? Math.min(cfg.fixedLength, bar.implicitWidth) : 0
    Layout.maximumWidth: Layout.minimumWidth
    Layout.fillHeight: true
}
