pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Templates as T
import "../../../../../desktop-enhancer/glass" as Material

// 托盘、时钟、歌词和任务预览沿用 Plasma 的弹窗遮罩和模糊。
Material.LiquidGlass {
    id: surface
    required property var host
    property bool calendar: false
    parent: host?.contentItem?.children[0] ?? null
    readonly property var frame: parent?.children[0] ?? null
    // 贴顶时主题改用 solid 资源，Plasma 会撤掉原先的模糊。此时由共享材质补回圆角区域。
    readonly property string path: frame?.imagePath ?? ""
    readonly property bool tooltip: path.endsWith("widgets/tooltip")
    visible: path.endsWith("dialogs/background") || tooltip
    adaptive: true
    blurWindow: path.startsWith("solid/")
    anchors.fill: parent
    enabled: false
    outlined: false
    glint: 0.82
    density: 0.8
    radius: tooltip ? 14 : 12
    Binding {
        target: surface.frame
        property: "opacity"
        when: surface.visible
        value: 0
        restoreMode: Binding.RestoreBindingOrValue
    }
    // 贴边时 Plasma 在内容容器上另画一条分隔线。仅隐藏这条线，保留布局间距和内容内的分隔线。
    Binding {
        target: surface.host?.mainItem?.children.find(item => item.imagePath === "widgets/line") ?? null
        property: "opacity"
        when: surface.visible && !surface.tooltip && !!target
        value: 0
        restoreMode: Binding.RestoreBindingOrValue
    }

    // 只给当前视图的今天与选中日期绘制高光。翻页、跨月或切到年视图时跟随原生日期模型。
    readonly property var month: calendar && visible ? host?.mainItem?.children.find(item => item.monthView)?.monthView : null
    // 页签由日历管理，切换日、月、年时只跟随当前页的标记。
    readonly property var calendarTabs: {
        for (const column of month?.viewHeader?.children ?? []) {
            for (const row of column.children) {
                const tabs = row.children.find(item => item instanceof T.TabBar)
                if (tabs) return tabs
            }
        }
        return null
    }
    Instantiator {
        active: !!surface.calendarTabs?.contentItem?.highlightItem
        delegate: SelectionLine { indicator: surface.calendarTabs?.contentItem?.highlightItem ?? null }
    }
    readonly property var cells: month?.viewHeader?.swipeView?.currentItem?.currentItem?.repeater?.parent ?? null
    // 日历按格插入日期。等同一轮布局完成后再绑定整页，避免每增加一天就重建已有的高光。
    Binding {
        target: marks
        property: "model"
        delayed: true
        value: surface.cells?.children.filter(day => day.objectName.startsWith("calendarCell-")) ?? []
    }
    Instantiator {
        id: marks
        model: 0
        // 选中日期变动时保持今天的绑定，避免旧高光卸载时把原生方块还原到新高光下。
        delegate: Loader {
            id: cell
            required property var modelData
            parent: modelData
            anchors.fill: parent
            z: -0.5
            enabled: false
            active: !!modelData && (modelData.selected || modelData.today || modelData.activeFocus)
            sourceComponent: Material.LiquidGlass {
                id: mark
                outlined: false
                radius: Math.min(14, height / 3)
                glint: cell.modelData?.activeFocus ? 1.3 : 0.75
                color: cell.modelData?.selected ? selectionColor(1, "#5378dbc7") : selectionColor(0.25, "#2f78dbc7")
                // 主题的焦点图层可能盖住日期。将焦点并入高光，保留文字、日程点和键盘焦点。
                readonly property Item focusLayer: cell.modelData?.children.find(item =>
                    item instanceof Loader && item.item?.imagePath === "widgets/button") ?? null
                readonly property Item hoverLayer: cell.modelData?.children.find(item =>
                    item instanceof Loader && item.z === -1) ?? null
                Binding {
                    target: mark.focusLayer
                    property: "opacity"
                    when: !!mark.focusLayer
                    value: 0
                }
                Binding {
                    target: mark.hoverLayer
                    property: "opacity"
                    when: !!mark.hoverLayer
                    value: 0
                }
            }
        }
    }
}
