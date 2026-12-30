pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Shapes
import org.kde.kirigami as Kirigami

// 只绘制指针附近的柔光。背景与模糊由所在分段或旧版 Colorizer 绘制。
Shape {
    id: lens
    objectName: "panelGlassLens"
    // 顶栏就绪后才跟随指针，停用时保留玻璃自身的静态渐变
    property bool tracking: true
    // 圆角处用曲线渲染保留平滑轮廓。
    preferredRendererType: Shape.CurveRenderer
    /**
     * 当前玻璃段或旧版 Colorizer 的圆角底图，卸载或编辑期间为空
     */
    readonly property Rectangle background: parent as Rectangle
    // 在前景按钮与背景共同的容器上观察悬停，旧版面板默认使用底图的父级
    property Item area: background?.parent ?? null
    // 内置顶栏从窗口获取指针，旧版面板与无原生背景的宿主沿用悬停处理器
    property QtObject pointerSource: null
    // 面板隐藏或编辑时立即收起光斑
    readonly property bool observing: tracking && !!area?.visible
    // 指针在本屏面板中的坐标，移出或暂停时为空
    readonly property var position: {
        if (!observing) return null
        if (!pointerSource) return pointer.hovered ? pointer.point.position : null
        const point = pointerSource.pointerPosition
        return point ? area.mapFromItem(null, point.x, point.y) : null
    }
    enabled: false
    height: background?.height ?? 0
    width: Math.min(background?.width ?? 0, height * 6)
    x: Math.max(0, Math.min(focusPoint.x - width / 2, (background?.width ?? 0) - width))

    // 全屏面板只使用一个观察器，点击、提示与滚轮仍交给前景。
    HoverHandler {
        id: pointer
        parent: lens.area
        target: null
        blocking: false
        enabled: lens.observing && !lens.pointerSource
        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
    }
    /**
     * 以背景左上角为原点的逻辑像素坐标，指针离开或进入面板边距时为空
     */
    readonly property var hoverPoint: {
        if (!background?.visible || !position) return null
        const point = Qt.point(position.x - background.x, position.y - background.y)
        return background.contains(point) ? point : null
    }
    /**
     * 在底图内移动时更新光心，移出后停在最后位置淡出
     */
    property point focusPoint
    onHoverPointChanged: if (hoverPoint) focusPoint = hoverPoint
    visible: observing && opacity > 0
    opacity: hoverPoint ? 1 : 0
    Behavior on opacity {
        enabled: observing && Kirigami.Units.shortDuration > 0
        NumberAnimation { duration: Kirigami.Units.shortDuration; easing.type: Easing.OutCubic }
    }

    // 两端使用背景的实际圆角，中段光斑在抵达自身边界前已完全透明。
    component Surface: PathRectangle {
        width: Math.max(0, lens.width - 2 * x)
        height: Math.max(0, lens.height - 2 * y)
        topLeftRadius: Math.max(0, (lens.background?.topLeftRadius ?? 0) - x)
        topRightRadius: Math.max(0, (lens.background?.topRightRadius ?? 0) - x)
        bottomLeftRadius: Math.max(0, (lens.background?.bottomLeftRadius ?? 0) - x)
        bottomRightRadius: Math.max(0, (lens.background?.bottomRightRadius ?? 0) - x)
    }

    /**
     * 硬件渲染纵向压缩渐变。软件后端忽略填充变换，改用未压缩的光心和半径
     */
    readonly property real stretch: GraphicsInfo.api === GraphicsInfo.Software ? 1
        : background?.border.width === 0 ? 1.45 : 2.5
    component Reflection: ShapePath {
        strokeWidth: -1
        fillTransform: Qt.matrix4x4(1, 0, 0, 0,
                                    0, 1 / lens.stretch, 0, 0,
                                    0, 0, 1, 0,
                                    0, 0, 0, 1)
        Surface {}
    }

    // 光心略偏向上缘。指针上下移动时，暗部随光心向对侧推移。
    Reflection {
        fillGradient: RadialGradient {
            centerX: lens.focusPoint.x - lens.x
            centerY: (lens.focusPoint.y * 0.8 - lens.height * 0.1) * lens.stretch
            focalX: centerX
            focalY: centerY
            centerRadius: lens.height * 1.12 * lens.stretch
            GradientStop { position: 0; color: "#36ffffff" }
            GradientStop { position: 0.36; color: "#1cffffff" }
            GradientStop { position: 0.72; color: "#16000000" }
            GradientStop { position: 1; color: "transparent" }
        }
    }

    // 内置玻璃与旧版 Colorizer 均开启指针曲面追光边，移开即散。
    Reflection {
        fillRule: ShapePath.OddEvenFill
        fillColor: "transparent"
        fillGradient: edgeLight
        // 贴近指针的轮廓高光，沿背光方向平滑转暗
        property RadialGradient edgeLight: RadialGradient {
            centerX: lens.focusPoint.x - lens.x
            centerY: lens.focusPoint.y * lens.stretch
            focalX: centerX
            focalY: centerY
            centerRadius: lens.height * 1.15 * lens.stretch
            GradientStop { position: 0; color: "#b8ffffff" }
            GradientStop { position: 0.42; color: "#48ffffff" }
            GradientStop { position: 0.78; color: "#28000000" }
            GradientStop { position: 1; color: "transparent" }
        }
        Surface {
            x: lens.background?.border.width === 0 ? 1.5 : 1
            y: lens.background?.border.width === 0 ? 1.5 : 1
        }
    }
}
