pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Shapes
import org.kde.kirigami as Kirigami

// 只绘制指针附近的反光和暗边。底图、模糊与前景组件仍由 Colorizer 和 Plasma 绘制。
Shape {
    id: lens
    objectName: "panelGlassLens"
    // 圆角处仅有一像素的亮边，用曲线渲染保留平滑轮廓。
    preferredRendererType: Shape.CurveRenderer
    /**
     * 当前屏幕的 Colorizer 圆角底图，组件卸载或编辑期间为空
     */
    readonly property Rectangle background: parent as Rectangle
    enabled: false
    height: background?.height ?? 0
    width: Math.min(background?.width ?? 0, height * 6)
    x: Math.max(0, Math.min(focusPoint.x - width / 2, (background?.width ?? 0) - width))

    // 与 Colorizer 一样在面板容器上观察悬停，图标、提示和按键事件仍交给原组件。
    HoverHandler {
        id: pointer
        parent: lens.background?.parent ?? null
        target: null
        blocking: false
        enabled: !!parent && !!lens.background?.visible && lens.height > 0 && lens.width > 0
        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
    }
    /**
     * 以背景左上角为原点的逻辑像素坐标，指针离开或进入面板边距时为空
     */
    readonly property var hoverPoint: {
        if (!background || !pointer.enabled || !pointer.hovered) return null
        const point = Qt.point(pointer.point.position.x - background.x, pointer.point.position.y - background.y)
        return background.contains(point) ? point : null
    }
    /**
     * 在底图内移动时更新光心，移出后停在最后位置淡出
     */
    property point focusPoint
    onHoverPointChanged: if (hoverPoint) focusPoint = hoverPoint
    visible: pointer.enabled && opacity > 0
    opacity: hoverPoint ? 1 : 0
    Behavior on opacity {
        enabled: pointer.enabled && Kirigami.Units.shortDuration > 0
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
    readonly property real stretch: GraphicsInfo.api === GraphicsInfo.Software ? 1 : 2.5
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
            GradientStop { position: 0; color: "#20f5fbff" }
            GradientStop { position: 0.35; color: "#12c8e5ff" }
            GradientStop { position: 0.72; color: "#16050911" }
            GradientStop { position: 1; color: "#00050911" }
        }
    }

    // 用内外两条轮廓画一像素宽的玻璃边缘，近侧高光与远侧阴影随指针交换。
    Reflection {
        fillRule: ShapePath.OddEvenFill
        fillGradient: RadialGradient {
            centerX: lens.focusPoint.x - lens.x
            centerY: lens.focusPoint.y * lens.stretch
            focalX: centerX
            focalY: centerY
            centerRadius: lens.height * 1.04 * lens.stretch
            GradientStop { position: 0; color: "#66ffffff" }
            GradientStop { position: 0.52; color: "#26c5e8ff" }
            GradientStop { position: 0.82; color: "#37020509" }
            GradientStop { position: 1; color: "#00020509" }
        }
        Surface { x: 1; y: 1 }
    }
}
