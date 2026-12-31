pragma ComponentBehavior: Bound
import QtQuick
import org.kde.kirigami as Kirigami
import "../../../../../desktop-enhancer/glass/state" as Ambient
import "../../../../../desktop-enhancer/glass" as Material

// 三栏共用启动器原生的全屏模糊，只有搜索框需要独立的玻璃背景。
Item {
    id: dashboard
    required property var host
    parent: host?.mainItem ?? null
    enabled: false
    readonly property Item shade: parent?.children.find(item => item instanceof Rectangle) ?? null
    readonly property var search: parent?.children.find(item => item.targetGrid !== undefined && item.background) ?? null
    readonly property Item row: parent?.children.find(item => item instanceof Row && item.children[2]?.visibleGrid !== undefined) ?? null
    // 模糊底层、搜索和应用区均就绪后才接管样式
    readonly property bool ready: !!shade && !!search && !!row
    // 打开时让网格从眼前轻微落定（Launchpad 景深感），不缩放模糊遮罩层。
    property real reveal: 1
    property bool animatedIn: false
    onReadyChanged: {
        if (ready && !animatedIn && Kirigami.Units.shortDuration > 0) {
            animatedIn = true
            reveal = 0
            revealAnim.restart()
        }
    }
    NumberAnimation {
        id: revealAnim
        target: dashboard
        property: "reveal"
        from: 0
        to: 1
        duration: 165
        easing.type: Easing.OutQuint
    }
    Binding {
        target: dashboard.row
        property: "scale"
        when: dashboard.ready && revealAnim.running
        value: 1 + 0.036 * (1 - dashboard.reveal)
        restoreMode: Binding.RestoreBindingOrValue
    }
    Binding {
        target: dashboard.row
        property: "opacity"
        when: dashboard.ready && revealAnim.running
        value: 0.25 + 0.75 * dashboard.reveal
        restoreMode: Binding.RestoreBindingOrValue
    }
    Binding {
        target: dashboard.search
        property: "opacity"
        when: dashboard.ready && !!dashboard.search && revealAnim.running
        value: 0.35 + 0.65 * dashboard.reveal
        restoreMode: Binding.RestoreBindingOrValue
    }
    // 保留字形与不透明应用图标的透明度差异，便于合成器只调整字色
    readonly property bool adaptive: ready && Ambient.Optics.registered
    // 在暗底保留清晰的浅字，浅底由共享前景着色器调整
    readonly property color ink: "#d6ffffff"
    Binding {
        target: dashboard.parent?.Kirigami.Theme ?? null
        property: "textColor"
        when: dashboard.adaptive && !!target
        value: dashboard.ink
        restoreMode: Binding.RestoreBindingOrValue
    }
    Binding {
        target: dashboard.search?.color !== undefined ? dashboard.search : null
        property: "color"
        when: dashboard.adaptive && !!target
        value: dashboard.ink
        restoreMode: Binding.RestoreBindingOrValue
    }
    Binding {
        target: dashboard.search?.placeholderTextColor !== undefined ? dashboard.search : null
        property: "placeholderTextColor"
        when: dashboard.adaptive && !!target
        value: "#acffffff"
        restoreMode: Binding.RestoreBindingOrValue
    }
    // 全部应用的字母标题有独立配色。只绑定分组标题，避免遍历每个应用的委托。
    readonly property Item groups: row?.children[2]?.visibleGrid?.children.find(item => item instanceof Flickable)
        ?.contentItem?.children.find(item => item instanceof Column) ?? null
    Instantiator {
        active: dashboard.adaptive && !!dashboard.groups
        model: [...(dashboard.groups?.children ?? [])]
        delegate: QtObject {
            id: section
            required property var modelData
            // 只调整所属字母标题的透明度，关闭启动器时还原
            property Binding heading: Binding {
                target: section.modelData?.children?.find(item => item.text !== undefined) ?? null
                property: "opacity"
                when: !!target
                value: 0.84
                restoreMode: Binding.RestoreBindingOrValue
            }
        }
    }
    // 分类列表和应用网格都沿用 Plasma 的选中项，避免给每一个应用增加背景
    readonly property Item categories: row?.children[3]?.children.find(
        item => item.contentItem instanceof ListView)?.contentItem ?? null
    Instantiator {
        active: dashboard.adaptive
        model: [
            dashboard.categories,
            ...(dashboard.row?.children[0]?.children.map(item => item.view) ?? []),
            dashboard.row?.children[2]?.visibleGrid?.view,
            ...(dashboard.groups?.children.map(section => section.itemGrid?.view) ?? [])
        ].filter(view => view?.highlightItem?.visible)
        // 选中项覆盖原生高光，避免下层壁纸和应用窗口改变选中色。
        delegate: Material.LiquidGlass {
            required property var modelData
            parent: modelData.highlightItem
            visible: !!parent && modelData.currentIndex >= 0
            enabled: false
            anchors.fill: parent
            radius: modelData instanceof ListView ? 8 : 14
            glint: 0.42
            color: selectionColor(1, "#3864b39d")
            z: wallpaperAccent.a > 0 ? 1 : -1
        }
    }
    Binding {
        target: dashboard.shade
        property: "color"
        when: dashboard.ready
        value: "#91000000"
        restoreMode: Binding.RestoreBindingOrValue
    }
    Binding {
        target: dashboard.search?.background ?? null
        property: "opacity"
        when: dashboard.ready
        value: 0
        restoreMode: Binding.RestoreBindingOrValue
    }

    Material.LiquidGlass {
        parent: dashboard.search
        visible: dashboard.ready
        enabled: false
        z: -2
        anchors.fill: parent
        anchors.leftMargin: -13
        anchors.rightMargin: -13
        radius: height / 2
        density: 0.35
        tint: dashboard.search?.text ? selectionColor(0.24, "#2561d6bd") : "#15ffffff"
    }
}
