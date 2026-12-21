pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

// 本屏共用一块玻璃底图。所有改动用 Binding 托管，进入编辑或卸载时恢复 Plasma 原值。
Item {
    id: glass
    required property Item grid
    required property Item panel
    required property QtObject title
    required property int inset
    required property real alpha
    readonly property Item host: grid?.parent?.parent ?? null
    readonly property Item surface: plate
    readonly property var frames: panel?.children.filter(child =>
        String(child.imagePath ?? "").endsWith("widgets/panel-background")) ?? []
    readonly property bool ready: enabled && !!host && !!panel && frames.length > 0
        && panel.hasOwnProperty("panelMask") && panel.hasOwnProperty("floatingTranslucentItemOffset")

    // 原生底图继续负责浮动几何与鼠标命中，只隐藏它的纹理。
    Instantiator {
        active: glass.ready
        model: glass.frames
        delegate: Binding {
            required property var modelData
            target: modelData
            property: "opacity"
            value: 0
        }
    }
    Binding {
        target: glass.panel
        property: "topShadowMargin"
        value: -(glass.panel?.height ?? 0) - 8
        when: glass.ready
    }
    Binding {
        target: glass.panel
        property: "bottomShadowMargin"
        value: -(glass.panel?.height ?? 0) - 8
        when: glass.ready
    }
    Binding {
        target: glass.panel
        property: "panelMask"
        when: glass.ready
        value: {
            if (!glass.ready) return undefined
            // 面板悬浮时的原生偏移由 Plasma 添加一次，贴边时仍沿用同一套圆角。
            const offset = glass.panel.floatingTranslucentItemOffset
            const p = glass.host.mapToItem(glass.panel, 0, 0)
            return glass.title.glassMask(Qt.rect(p.x - offset.x, p.y - offset.y,
                plate.width, plate.height), plate.radius)
        }
    }
    Binding { target: glass.host; property: "anchors.leftMargin"; value: -2; when: glass.ready }
    Binding { target: glass.host; property: "anchors.rightMargin"; value: -2; when: glass.ready }
    Binding { target: glass.host; property: "anchors.topMargin"; value: glass.inset; when: glass.ready }
    Binding { target: glass.host; property: "anchors.bottomMargin"; value: glass.inset; when: glass.ready }
    Binding { target: glass.grid; property: "columnSpacing"; value: 0; when: glass.ready }
    Binding { target: glass.grid; property: "rowSpacing"; value: 0; when: glass.ready }

    /**
     * 查找本组件显示树的文字与图标，弹窗位于其他窗口，不参与配色。
     * @param item 当前面板内的组件节点
     */
    function labels(item: Item): list<Item> {
        if (!item) return []
        if (item instanceof Text || item instanceof Kirigami.Icon) return [item]
        const result = []
        for (const child of item.children) result.push(...labels(child))
        return result
    }

    // 数值为左右留白。两套顶栏的时钟和任务列表按原配置分别取值。
    readonly property var margins: ({
        "org.kde.plasma.kickerdash": [4, 3],
        "com.zlx.windowtitle": [4, 8],
        "org.kde.plasma.digitalclock": inset === 2 ? [14, 14] : [12, 12],
        "org.kde.plasma.icontasks": [inset === 2 ? 12 : 9, 8],
        "com.zlx.lxpanellyrics": [13, 10],
        "org.kde.plasma.showdesktop": [0, 6],
        "org.kde.plasma.systemtray": [0, 0]
    })
    Instantiator {
        active: glass.ready
        model: glass.grid?.children ?? []
        delegate: QtObject {
            id: cell
            required property var modelData
            readonly property string plugin: modelData?.applet?.plasmoid?.pluginName ?? ""
            readonly property var padding: glass.margins[plugin]
            readonly property int vertical: plugin === "org.kde.plasma.icontasks" ? 1 : glass.inset + 2
            readonly property string foreground: {
                if (plugin === "org.kde.plasma.systemtray") return "#e6e6e6"
                if (plugin === "com.zlx.windowtitle") return "#f3f3f3"
                if (plugin === "org.kde.plasma.digitalclock" || plugin === "org.kde.plasma.kickerdash") return "#ffffff"
                return ""
            }
            // 只为这些组件内实际绘制的文本和主题图标设色，保留彩色应用图标。
            property Instantiator ink: Instantiator {
                model: cell.foreground ? glass.labels(cell.modelData) : []
                delegate: Binding {
                    required property var modelData
                    target: modelData instanceof Text ? modelData : (modelData?.Kirigami.Theme ?? null)
                    property: modelData instanceof Text ? "color" : "textColor"
                    value: cell.foreground
                    when: !!target
                }
            }
            property Binding left: Binding {
                target: cell.modelData
                property: "Layout.leftMargin"
                value: cell.padding?.[0] ?? 0
                when: !!cell.padding
            }
            property Binding right: Binding {
                target: cell.modelData
                property: "Layout.rightMargin"
                value: cell.padding?.[1] ?? 0
                when: !!cell.padding
            }
            property Binding top: Binding {
                target: cell.modelData
                property: "Layout.topMargin"
                value: cell.vertical
                when: !!cell.padding
            }
            property Binding bottom: Binding {
                target: cell.modelData
                property: "Layout.bottomMargin"
                value: cell.vertical
                when: !!cell.padding
            }
        }
    }
    // 时钟胶囊只创建一次，跟随布局移动，不改动时钟自身的事件处理。
    readonly property Item clockItem: grid?.children.find(
        child => child.applet?.plasmoid?.pluginName === "org.kde.plasma.digitalclock") ?? null
    Rectangle {
        parent: glass.clockItem
        visible: glass.ready && !!glass.clockItem
        enabled: false
        z: -1
        anchors.fill: parent
        anchors.leftMargin: glass.inset === 2 ? -14 : -12
        anchors.rightMargin: anchors.leftMargin
        radius: height / 2
        color: Qt.rgba(1, 1, 1, 0.155)
    }
    Rectangle {
        id: plate
        parent: glass.host
        anchors.fill: parent
        z: -1
        visible: glass.ready
        radius: height / 2
        color: Qt.rgba(21 / 255, 21 / 255, 21 / 255, glass.alpha)
    }
}
