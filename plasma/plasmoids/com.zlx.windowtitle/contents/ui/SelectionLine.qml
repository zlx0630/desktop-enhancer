pragma ComponentBehavior: Bound
import QtQuick
import "../../../../../desktop-enhancer/glass/palette" as Palette

// 保留原生页签的位置和淡入淡出，只替换主题 SVG 里固定颜色的底线。
Rectangle {
    id: line
    required property Item indicator
    parent: indicator?.parent ?? null
    readonly property bool ready: !!parent && color.a > 0 && indicator?.imagePath === "widgets/tabbar"
    enabled: false
    visible: ready && opacity > 0 && width > 0
    opacity: indicator?.opacity ?? 0
    color: Palette.Wallpaper.accent(Screen.name)
    width: Math.max(0, (indicator?.width ?? 0) - 8)
    height: 3
    radius: height / 2
    x: (indicator?.x ?? 0) + 4
    y: (indicator?.y ?? 0) + (indicator?.height ?? 0) - height
    z: indicator?.z ?? 0
    Binding {
        target: line.indicator
        property: "visible"
        when: line.ready
        value: false
        restoreMode: Binding.RestoreBindingOrValue
    }
}
