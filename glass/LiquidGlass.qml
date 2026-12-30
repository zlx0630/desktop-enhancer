pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Shapes
import "state" as Ambient
import "palette" as Palette

// 顶栏、切换器和通知共用的材质。宿主只提供几何、可用的取样和语义色。
Rectangle {
    id: glass
    // 无法按背景调光时使用的中性遮光强度，范围 0 到 1
    property real density: blurWindow && !frosted ? 0.94 : 0.72
    // 独立窗口可申请 KWin 模糊。内嵌组件不改动宿主遮罩
    property bool blurWindow: false
    // 只有直接铺在合成背景上的表面交给 KWin 调光，内层标签和选中态保留语义色。
    property bool adaptive: blurWindow
    readonly property bool refracting: adaptive && Ambient.Optics.registered && (!blurWindow || frosted)
    // 宿主完成入场、尚未退场时才允许提交，避免动画中反复计算遮罩
    property bool settled: true
    // 模糊插件不可用时保留可读底色
    readonly property bool frosted: blurLoader.item?.applied ?? false
    // 选中、未读等状态叠加的半透明颜色
    property color tint: "transparent"
    // 选中态共用本屏壁纸色，透明度由控件层级决定。没有壁纸数据时沿用各自的主题色。
    readonly property color wallpaperAccent: Palette.Wallpaper.accent(Screen.name)
    function selectionColor(alpha: real, fallback: color): color {
        return wallpaperAccent.a > 0 ? Qt.alpha(wallpaperAccent, alpha) : fallback
    }
    // 实色选中项按主色亮度决定字色。
    readonly property color selectionInk: {
        const c = wallpaperAccent
        const light = 0.2126 * Math.pow(c.r, 2.2) + 0.7152 * Math.pow(c.g, 2.2) + 0.0722 * Math.pow(c.b, 2.2)
        return light > 0.185 ? "#060606" : "white"
    }
    // 浮在壁纸上的小块玻璃可增加弧面明暗，零值保留弹窗原有的透明度。
    property real curveOpacity: 0
    // 内嵌卡片减弱边光，避免和外层玻璃叠出两道亮框
    property real glint: 1
    // 默认让内嵌卡片、时钟和独立窗口共用柔光，不在相邻区域叠加描边
    property bool outlined: false
    // 宿主提供的纹理。没有纹理时只绘制渐变和高光，不创建着色器
    property Item texture: null
    // 本段相对于纹理左上角的坐标，单位为逻辑像素
    property point sampleOrigin: Qt.point(x, y)
    // 可选的卡片边界指针追光：仅当宿主提供 revealHost 时按需加载，默认零开销。
    property Item revealHost: null
    property point revealPoint: Qt.point(-10000, -10000)
    property bool revealActive: false
    property color revealColor: "white"
    property real revealRadius: 132
    // 壁纸回退时与顶栏的 4 像素折射带一致，小图标按高度收窄
    readonly property real bevel: Math.min(0.19, 4 / Math.max(1, height))

    radius: Math.min(24, width / 2, height / 2)
    antialiasing: true
    // 合成器已按背景亮度处理对比度时，普通表面完全透出模糊底图。
    color: refracting ? tint : Qt.tint(Qt.alpha("black", density), tint)
    border.width: outlined ? 1 : 0
    border.color: Qt.alpha("white", 0.40 * glint)
    gradient: outlined ? edged : soft
    /**
     * 在同一层渐变中绘制中性弧面，最上层保留未读等状态色。
     * @param level 弧面当前位置的灰度，范围 0 到 1。
     * @param reflection 普通玻璃的白光不透明度。
     */
    function softColor(level: real, reflection: real): color {
        if (curveOpacity > 0) return Qt.tint(Qt.rgba(level, level, level, curveOpacity), color)
        if (reflection === 0) return color
        return Qt.tint(color, Qt.alpha("white", reflection * glint))
    }
    Gradient {
        id: soft
        GradientStop { position: 0; color: glass.softColor(0.80, 0.085) }
        GradientStop { position: 0.38; color: glass.softColor(0.62, 0) }
        GradientStop { position: 0.76; color: glass.softColor(0.36, 0) }
        GradientStop { position: 1; color: glass.softColor(0.46, 0.028) }
    }
    Gradient {
        id: edged
        GradientStop { position: 0; color: Qt.alpha("white", 0.61 * glass.glint) }
        GradientStop { position: glass.bevel * 0.29; color: Qt.tint(glass.color, Qt.alpha("white", 0.22 * glass.glint)) }
        GradientStop { position: glass.bevel; color: Qt.tint(glass.color, Qt.alpha("white", 0.07 * glass.glint)) }
        GradientStop { position: 0.47; color: glass.color }
        GradientStop { position: 1 - glass.bevel; color: glass.color }
        GradientStop { position: 1 - glass.bevel * 0.26; color: Qt.tint(glass.color, Qt.alpha("white", 0.08 * glass.glint)) }
        GradientStop { position: 1; color: Qt.alpha("white", 0.46 * glass.glint) }
    }
    Loader {
        id: blurLoader
        active: glass.blurWindow
        source: "GlassLayer.qml"
        onLoaded: {
            // 按窗口内容原点换算一次，排除通知弹窗的透明外边。
            item.bounds = Qt.binding(() => glass.visible && glass.settled && glass.parent && glass.Window.window
                ? glass.parent.mapToItem(glass.Window.contentItem, glass.x, glass.y, glass.width, glass.height)
                : Qt.rect(0, 0, 0, 0))
            item.corner = Qt.binding(() => glass.radius)
        }
    }
    // 仅为需要轮廓的弹窗和卡片绘制内侧暗线。
    Rectangle {
        visible: glass.outlined
        anchors.fill: parent
        anchors.margins: 1
        radius: Math.max(0, glass.radius - 1)
        color: "transparent"
        border.color: Qt.alpha("black", 0.14 * glass.glint)
        enabled: false
    }
    Loader {
        anchors.fill: parent
        enabled: false
        active: !!glass.texture && width > 0 && height > 0 && GraphicsInfo.api !== GraphicsInfo.Software
        sourceComponent: ShaderEffect {
            // 同屏所有胶囊共用同一纹理，坐标用实际尺寸归一化
            property variant wallpaper: glass.texture
            // 左上角和绘制尺寸，单位为逻辑像素
            property vector4d area: Qt.vector4d(glass.sampleOrigin.x, glass.sampleOrigin.y, width, height)
            // 取样范围、圆角半径和折射带宽，单位为逻辑像素
            property vector4d rim: Qt.vector4d(glass.texture?.width ?? 1, glass.texture?.height ?? 1,
                glass.radius, glass.bevel * height)
            fragmentShader: Qt.resolvedUrl("liquid.frag.qsb")
        }
    }
    Loader {
        anchors.fill: parent
        enabled: false
        z: 5
        active: !!glass.revealHost && glass.width > 0 && glass.height > 0 && GraphicsInfo.api !== GraphicsInfo.Software
        sourceComponent: Shape {
            id: rimReveal
            preferredRendererType: Shape.CurveRenderer
            readonly property point local: glass.revealHost
                ? glass.revealHost.mapToItem(glass, glass.revealPoint.x, glass.revealPoint.y)
                : Qt.point(-10000, -10000)
            readonly property bool near: glass.revealActive
                && local.x >= -glass.revealRadius && local.x <= glass.width + glass.revealRadius
                && local.y >= -glass.revealRadius && local.y <= glass.height + glass.revealRadius
            visible: opacity > 0.005
            opacity: near ? 1 : 0
            Behavior on opacity {
                NumberAnimation { duration: 140; easing.type: Easing.OutCubic }
            }
            ShapePath {
                strokeWidth: -1
                fillGradient: RadialGradient {
                    centerX: rimReveal.local.x
                    centerY: rimReveal.local.y
                    focalX: rimReveal.local.x
                    focalY: rimReveal.local.y
                    centerRadius: glass.revealRadius * 1.1
                    GradientStop { position: 0; color: Qt.alpha(glass.revealColor, 0.14) }
                    GradientStop { position: 0.55; color: Qt.alpha(glass.revealColor, 0.04) }
                    GradientStop { position: 1; color: "transparent" }
                }
                PathRectangle {
                    x: 0; y: 0
                    width: glass.width; height: glass.height
                    radius: glass.radius
                }
            }
            ShapePath {
                strokeWidth: -1
                fillRule: ShapePath.OddEvenFill
                fillGradient: RadialGradient {
                    centerX: rimReveal.local.x
                    centerY: rimReveal.local.y
                    focalX: rimReveal.local.x
                    focalY: rimReveal.local.y
                    centerRadius: glass.revealRadius
                    GradientStop { position: 0; color: Qt.alpha(glass.revealColor, 0.86) }
                    GradientStop { position: 0.36; color: Qt.alpha(glass.revealColor, 0.36) }
                    GradientStop { position: 0.75; color: Qt.alpha(glass.revealColor, 0.08) }
                    GradientStop { position: 1; color: "transparent" }
                }
                PathRectangle {
                    x: 0; y: 0
                    width: glass.width; height: glass.height
                    radius: glass.radius
                }
                PathRectangle {
                    x: 1.6; y: 1.6
                    width: Math.max(0, glass.width - 3.2)
                    height: Math.max(0, glass.height - 3.2)
                    radius: Math.max(0, glass.radius - 1.6)
                }
            }
        }
    }
}
