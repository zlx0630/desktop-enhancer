pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import "../../../../../desktop-enhancer/glass" as Material
import "../../../../../desktop-enhancer/glass/state" as Ambient
import org.kde.kirigami as Kirigami
import org.kde.plasma.core as PlasmaCore

// 只重绘本屏的顶栏背景。进入编辑或卸载时恢复 Plasma 原值。
Item {
    id: glass
    required property Item grid
    required property Item panel
    required property QtObject title
    required property int inset
    required property real alpha
    /**
     * 由本屏的标题组件提供壁纸和指针位置。没有可用纹理时保留 KWin 模糊和渐变底色
     */
    property QtObject backdrop: null
    Image {
        id: strip
        objectName: "panelWallpaperStrip"
        visible: false
        cache: false
        asynchronous: true
        source: glass.ready && !Ambient.Optics.registered ? (glass.backdrop?.source ?? "") : ""
    }
    /**
     * 与标题换窗共用系统速度，单位为毫秒。关闭动画时立即使用最终布局
     */
    property int transitionDuration: Math.round(Kirigami.Units.shortDuration * 1.5)
    onTransitionDurationChanged: if (transitionDuration <= 0) titleSlide.complete()
    readonly property Item host: grid?.parent?.parent ?? null
    readonly property Item surface: plate
    // 标题只保留实际图标槽的宽度。没有矩形保护接口时任务栏继续整段保护。
    property real titleIconWidth: 0
    // 单排任务在图标下方预留一行会随背景变色的状态标记
    readonly property bool separateMarks: plate.markerTop > 0 && !!backdrop?.publishTrayIcons
    readonly property vector4d iconAreas: Qt.vector4d(plate.titleBox.x + 7,
        plate.titleBox.x + 7 + titleIconWidth, plate.tasks.x, separateMarks ? plate.tasks.x : plate.tasks.right)
    // 只取顶栏可见网格，折叠菜单属于独立窗口。不同 Plasma 版本可能在容器内再包一层托盘。
    readonly property GridView trayGrid: {
        const tray = plate.cells["org.kde.plasma.systemtray"]
        if (!tray?.visible) return null
        const applet = tray.applet
        return applet?.visibleLayout ?? applet?.children?.find(item => item.visibleLayout instanceof GridView)?.visibleLayout ?? null
    }
    // 应用图标在面板内的矩形，每四项依次为左上角坐标和宽高，单位为逻辑像素。
    readonly property list<int> trayIcons: {
        const content = trayGrid?.contentItem
        if (!content?.visible) return []
        // 1. 订阅嵌套容器的位置和滚动偏移，托盘移动、反向排列时仍按实际槽位计算。
        let x = 0
        let y = 0
        for (let item = content; item && item !== glass.panel; item = item.parent) {
            x += item.x
            y += item.y
        }
        // 2. 保护完整的应用图标和角标。系统小组件与明确使用符号图标的项目继续自适应。
        const boxes = []
        for (const slot of content.children) {
            if (!slot.visible || slot.width <= 0 || slot.height <= 0) continue
            const type = slot.model?.itemType
            if (type !== "StatusNotifier" && type !== "BackgroundApp") continue
            if (slot.model.IconName?.endsWith("-symbolic")) continue
            boxes.push(Math.round(x + slot.x), Math.round(y + slot.y), Math.round(slot.width), Math.round(slot.height))
        }
        return boxes
    }
    // 图标和角标仍保持原色。只按任务组几何发布一次，焦点滑动和单个图标缩放不发消息。
    readonly property list<int> protectedIcons: {
        if (!separateMarks) return trayIcons
        const left = Math.floor(plate.tasks.x)
        return [left, 0, Math.ceil(plate.tasks.right) - left, plate.markerTop, ...trayIcons]
    }
    // 仅布局、输出或合成器可用性变化时合并发布。没有定时轮询。
    readonly property bool publishable: ready && Ambient.Optics.registered && !!backdrop?.publishIcons
    onPublishableChanged: if (publishable) publishIcons.restart()
    onIconAreasChanged: if (publishable) publishIcons.restart()
    onProtectedIconsChanged: if (publishable) publishIcons.restart()
    readonly property string panelOutput: Screen.name
    onPanelOutputChanged: if (publishable) publishIcons.restart()
    Timer {
        id: publishIcons
        interval: 0
        onTriggered: {
            if (!glass.publishable) return
            // 先建立图标的矩形保护，再放开任务组下沿的反色区域。
            glass.backdrop.publishTrayIcons?.(glass.protectedIcons)
            glass.backdrop.publishIcons(glass.iconAreas)
        }
    }
    readonly property var frames: panel?.children.filter(child =>
        String(child.imagePath ?? "").endsWith("widgets/panel-background")) ?? []
    readonly property bool ready: enabled && !!host && !!panel && frames.length > 0
        && panel.hasOwnProperty("panelMask") && panel.hasOwnProperty("floatingTranslucentItemOffset")
    // 标题和玻璃由同一个小组件创建，等标题完成主题初始化后再绑定字形与前景色。
    property bool titleReady: false
    Component.onCompleted: Qt.callLater(() => glass.titleReady = true)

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
            if (!glass.ready || !glass.panel || !glass.title) return undefined
            // Plasma 会把浮动偏移加回遮罩。各段已使用屏幕上沿作为原点。
            const offset = glass.panel.floatingTranslucentItemOffset
            return glass.title.glassMask(plate.sections, plate.radius, offset)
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

    // 外部顶栏歌词插件兼容列表，便于后续扩展而不改动布局逻辑。
    readonly property var lyricsPlugins: ["com.zlx.lxpanellyrics"]
    function isLyricsPlugin(name: string): bool {
        return lyricsPlugins.indexOf(name) >= 0
    }
    // 数值为左右留白。两套顶栏的时钟和任务列表按原配置分别取值。
    readonly property var margins: ({
        "org.kde.plasma.kickerdash": [4, 6],
        "org.desktopenhancer.windowtitle": [8, 13],
        "org.kde.plasma.digitalclock": inset === 2 ? [14, 14] : [12, 12],
        "org.kde.plasma.icontasks": [inset === 2 ? 12 : 9, 8],
        "com.zlx.lxpanellyrics": [13, 10],
        "org.kde.plasma.showdesktop": [6, 4],
        "org.kde.plasma.systemtray": [0, 0]
    })
    // 每块屏幕只监听自己的应用面板，关闭后释放搜索框背景和文字配色绑定。
    readonly property var dashboard: grid?.children.find(item =>
        item.applet?.plasmoid?.pluginName === "org.kde.plasma.kickerdash")?.applet.fullRepresentationItem?.dashWindow ?? null
    Instantiator {
        active: glass.ready && !!glass.dashboard?.visible
        delegate: DashboardGlass { host: glass.dashboard }
    }
    Instantiator {
        active: glass.ready
        model: glass.grid?.children ?? []
        delegate: QtObject {
            id: cell
            required property var modelData
            readonly property string plugin: modelData?.applet?.plasmoid?.pluginName ?? ""
            // 空任务栏和已收起的歌词仍有原生容器，按内容状态释放边距，避免宽度变化触发反复布局
            readonly property var padding: {
                if (plugin === "org.kde.plasma.icontasks" && plate.tasksEmpty) return [0, 0]
                if (glass.isLyricsPlugin(plugin) && modelData.applet.contentVisible === false) return [0, 0]
                return glass.margins[plugin]
            }
            /**
             * 时钟、托盘和歌词共用 Plasma 的弹窗容器，未匹配到窗口时保留原样
             */
            readonly property var popupContainers: plugin === "org.kde.plasma.digitalclock" || plugin === "org.kde.plasma.systemtray"
                || glass.isLyricsPlugin(plugin)
                ? [...(modelData.applet.children ?? [])] : []
            // 托盘直接绘制活动标记，时钟和歌词的标记在紧凑容器里。
            property Item indicator: null
            property Binding indicatorLink: Binding {
                target: cell
                property: "indicator"
                // 插入或移除底线也会改变子项，等本轮原生布局完成后再交给委托。
                delayed: true
                value: {
                    for (const container of cell.popupContainers) {
                        if (container.imagePath === "widgets/tabbar") return container
                        const mark = container.children.find(child => child.imagePath === "widgets/tabbar")
                        if (mark) return mark
                    }
                    return null
                }
            }
            property Instantiator activeLine: Instantiator {
                active: !!cell.indicator && !cell.trayMarker
                delegate: SelectionLine { indicator: cell.indicator }
            }
            // 只有系统托盘提供活动入口。日历、歌词和没有入口信息的旧版托盘沿用原标记。
            readonly property bool trayMarker: plugin === "org.kde.plasma.systemtray"
                && !!glass.trayGrid && cell.indicator?.highlightedItem !== undefined
            property Instantiator trayLine: Instantiator {
                active: cell.trayMarker
                delegate: TraySelection {
                    indicator: cell.indicator
                    grid: glass.trayGrid
                    panel: glass.panel
                    popup: cell.popup
                    backdrop: glass.publishable ? glass.backdrop : null
                    duration: glass.transitionDuration
                }
            }
            /**
             * 容器变动时重新定位弹窗。data 列表没有通知信号，不能直接放进属性绑定
             */
            property PlasmaCore.AppletPopup popup: null
            onPopupContainersChanged: {
                // 替换前先释放旧窗口的动画设置，只检查组件的直接容器。
                popup = null
                for (const container of popupContainers) {
                    const window = container.data.find(item => item instanceof PlasmaCore.AppletPopup
                        && item.objectName === "popupWindow")
                    if (window) {
                        popup = window
                        break
                    }
                }
            }
            // 弹窗打开时才附上背景。托盘内部切换设备页会沿用同一个窗口。
            property Instantiator popupSurface: Instantiator {
                active: !!cell.popup?.visible
                delegate: PopupGlass {
                    host: cell.popup
                    calendar: cell.plugin === "org.kde.plasma.digitalclock"
                }
            }
            // 原生滑动会裁掉从图标展开的半幅画面。歌词保留自己的展开动画。
            property Binding popupAnimation: Binding {
                target: cell.popup
                property: "animated"
                when: !!cell.popup && !glass.isLyricsPlugin(cell.plugin)
                value: false
                restoreMode: Binding.RestoreBindingOrValue
            }
            readonly property int vertical: plugin === "org.kde.plasma.icontasks" ? 1 : glass.inset + 2
            readonly property string foreground: {
                if (plugin === "org.kde.plasma.systemtray") return "#f4f6fa"
                if (plugin === "org.desktopenhancer.windowtitle" || plugin === "org.kde.plasma.digitalclock"
                        || plugin === "org.kde.plasma.kickerdash") return "#ffffff"
                return ""
            }
            // 只为这些组件内实际绘制的文本和主题图标设色，保留彩色应用图标。
            property Instantiator ink: Instantiator {
                active: cell.plugin !== "org.desktopenhancer.windowtitle" || glass.titleReady
                model: cell.foreground ? glass.labels(cell.modelData) : []
                delegate: QtObject {
                    id: inkItem
                    required property var modelData
                    // 只接管标题与时钟的字形，不覆盖标题的字号和时钟的自动适配。
                    readonly property Text panelText: modelData instanceof Text
                        && (cell.plugin === "org.desktopenhancer.windowtitle" || cell.plugin === "org.kde.plasma.digitalclock")
                        ? modelData : null
                    property Binding family: Binding {
                        target: inkItem.panelText
                        property: "font.family"
                        value: Qt.application.font.family
                        when: !!target
                    }
                    property Binding weight: Binding {
                        target: inkItem.panelText
                        property: "font.weight"
                        value: Font.Medium
                        when: !!target
                    }
                    // Qt 会优先匹配继承的 Regular 样式，单改字重仍可能选到常规字形。
                    property Binding face: Binding {
                        target: inkItem.panelText
                        property: "font.styleName"
                        value: "Medium"
                        when: !!target
                    }
                    // 仅缩小单行时钟中的星期，日期、时区和隐藏的测量标签继续沿用原有字号。
                    readonly property bool weekday: cell.plugin === "org.kde.plasma.digitalclock"
                        && panelText?.parent?.parent?.objectName === "digital-clock-compactrepresentation"
                        && panelText.fontSizeMode === Text.VerticalFit
                        && cell.modelData.applet.plasmoid.configuration?.dateFormat === "custom"
                        && /^dddd?$/.test(cell.modelData.applet.plasmoid.configuration.customDateFormat)
                    // 原生标签保留时间、宽度和无障碍内容。仅在分级文字完整可见时隐藏原字形。
                    readonly property bool split: !!panelText && panelText === digits.source && digits.visible
                    property Binding clockSize: Binding {
                        target: inkItem.panelText
                        property: "font.pixelSize"
                        value: {
                            if (inkItem.weekday) return glass.inset === 2 ? 15 : 14
                            return glass.inset === 2 ? 19 : 17
                        }
                        when: !!target && cell.plugin === "org.kde.plasma.digitalclock" && target.fontSizeMode === Text.VerticalFit
                    }
                    property Binding rendering: Binding {
                        target: inkItem.panelText
                        property: "renderType"
                        value: Text.NativeRendering
                        when: !!target
                    }
                    property Binding foreground: Binding {
                        target: inkItem.modelData instanceof Text ? inkItem.modelData : (inkItem.modelData?.Kirigami.Theme ?? null)
                        property: inkItem.modelData instanceof Text ? "color" : "textColor"
                        value: {
                            if (inkItem.split) return "transparent"
                            return inkItem.weekday ? Qt.alpha(cell.foreground, 0.85) : cell.foreground
                        }
                        when: !!target
                    }
                    // 自适应字色已经区分明暗，去掉一像素底影以免深字出现重影。回退到固定浅字时恢复底影。
                    property Binding shadow: Binding {
                        target: inkItem.modelData instanceof Text ? inkItem.modelData : null
                        property: "style"
                        value: Ambient.Optics.registered || inkItem.split ? Text.Normal : Text.Raised
                        when: !!target
                    }
                    property Binding shadowColor: Binding {
                        target: inkItem.shadow.target
                        property: "styleColor"
                        value: "#90091626"
                        when: !!target
                    }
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
    // 沿用原生时钟的时区、计时、手势和预留宽度。时间变化只更新字形，不重排任务图标。
    Row {
        id: digits
        objectName: "panelClockDigits"
        // 单行时钟把时间放在网格首位。只在组件树变动时定位，避免每秒遍历整个面板。
        readonly property Text source: {
            if (!glass.ready) return null
            return glass.labels(glass.clockItem).find(label =>
                label instanceof Text && label.parent instanceof Grid && label.parent.children[0] === label
                && label.parent.parent?.parent?.objectName === "digital-clock-compactrepresentation") ?? null
        }
        parent: source
        anchors.centerIn: parent
        enabled: false
        // 不拆分包含上下午、非标准分隔符或本地化数字的时间，窄面板上直接交还原生绘制。
        visible: source?.fontSizeMode === Text.VerticalFit && /^\d{1,2}:\d{2}:\d{2}$/.test(source.text)
            && implicitWidth <= source.width && implicitHeight <= source.height
        Material.GlassText {
            id: minutes
            text: digits.source?.text.slice(0, -3) ?? ""
            font.pixelSize: glass.inset === 2 ? 18 : 16
            font.features: ({ "tnum": 1 })
            color: "white"
            style: Ambient.Optics.registered ? Text.Normal : Text.Raised
            styleColor: "#90091626"
            Accessible.ignored: true
        }
        Material.GlassText {
            anchors.baseline: minutes.baseline
            text: digits.source?.text.slice(-3) ?? ""
            font.pixelSize: glass.inset === 2 ? 14 : 13
            font.features: minutes.font.features
            color: Qt.alpha("white", 0.8)
            style: minutes.style
            styleColor: minutes.styleColor
            Accessible.ignored: true
        }
    }
    // 计算与当前壁纸主色保持高反差的未读/免打扰语义色；壁纸换色时自动避开相近色相。
    function contrastUnreadColor(bg: color, tone: string, inhibited: bool): color {
        let h = inhibited ? 252 : (tone === "chat" ? 16 : 208)
        const s = inhibited ? 0.72 : (tone === "chat" ? 0.78 : 0.76)
        const l = inhibited ? 0.58 : (tone === "chat" ? 0.56 : 0.54)
        if (bg.a > 0 && bg.hslSaturation > 0.14 && bg.hslHue >= 0) {
            const bgHue = bg.hslHue * 360
            const dist = (a, b) => Math.min(Math.abs(a - b), 360 - Math.abs(a - b))
            if (dist(h, bgHue) < 65) {
                const candidates = inhibited ? [172, 316] : (tone === "chat" ? [176, 332] : [34, 326])
                h = dist(candidates[0], bgHue) >= dist(candidates[1], bgHue) ? candidates[0] : candidates[1]
            }
        }
        return Qt.hsla(h / 360, s, l, 1)
    }
    /**
     * 消息和音量提示都是网格外的浮层。只跟随本屏实际展开的一个，消息优先
     */
    readonly property Item status: grid?.parent?.children.find(
        item => item?.objectName === "messageIslandClock") ?? null
    // 新未读消息到达时只播放一次温和边缘呼吸光，结束后零开销。
    property real clockPulse: 0
    property int lastUnread: 0
    readonly property int currentUnread: status?.unread ?? 0
    onCurrentUnreadChanged: {
        if (currentUnread > lastUnread && transitionDuration > 0 && !overlay)
            unreadPulseAnim.restart()
        lastUnread = currentUnread
    }
    SequentialAnimation {
        id: unreadPulseAnim
        loops: 1
        NumberAnimation { target: glass; property: "clockPulse"; from: 0; to: 1; duration: 340; easing.type: Easing.OutSine }
        NumberAnimation { target: glass; property: "clockPulse"; from: 1; to: 0; duration: 520; easing.type: Easing.InOutSine }
    }
    // 当前时钟上的通知预览，副屏可能没有
    readonly property Item preview: status?.preview ?? null
    readonly property Item meter: grid?.parent?.children.find(item => item?.objectName === "clockMeter") ?? null
    readonly property Item overlay: preview?.visible ? preview : (meter?.visible ? meter : null)
    // 玻璃可透出下层内容。淡出整个原时钟，保留布局、定位与点击入口。
    Binding {
        target: glass.clockItem
        property: "opacity"
        value: Math.max(0, 1 - 3 * (glass.overlay?.progress ?? 0))
        when: glass.ready && !!glass.clockItem && !!glass.overlay
        restoreMode: Binding.RestoreBindingOrValue
    }
    // 只向同屏通知与音量组件提供布局，原时钟仍接收日历和未读点击。
    Item {
        id: clockFace
        objectName: "panelClockGlass"
        parent: glass.clockItem
        visible: glass.ready && !!glass.clockItem
        enabled: false
        // 时钟的左右边距与面板布局一致
        readonly property int inset: glass.inset === 2 ? 14 : 12
        // 标题变长或小屏空间不足时停止向左展开，给两段之间保留间隙
        readonly property real capacity: Math.max(plate.clock.width,
            plate.clock.right - Math.max(4, plate.titleBox.right + plate.gap))
    }

    Item {
        id: plate
        parent: glass.panel
        z: -1
        visible: glass.ready
        width: glass.panel?.width ?? 0
        height: glass.panel?.height ?? 0
        // 大小顶栏分别留出三像素和两像素，保留原面板的满高点击区
        readonly property int air: glass.inset + 1
        // 标题和展开的时钟之间至少留出的透明间隙
        readonly property int gap: 5
        // 小段按短边收圆，遮罩与可见材质使用同一上限
        readonly property real radius: Math.max(0, height / 2 - air)
        // 组件表只在面板增删项目时重建，动画和时间跳秒均不遍历面板树
        readonly property var cells: {
            const result = {}
            for (const cell of glass.grid?.children ?? []) {
                const id = cell.applet?.plasmoid?.pluginName
                if (id) result[id] = cell
            }
            return result
        }
        // 原生面板在首轮布局后才应用外层边距。逐层订阅水平偏移，避免背景停在初始坐标
        readonly property real gridLeft: {
            let left = 0
            for (let item = glass.grid; item && item !== glass.panel; item = item.parent) left += item.x
            return left
        }
        /**
         * 保留各组件独立的原生命中区，背景只在实际内容范围外增加留白。
         * @param cell 当前组件所在的网格单元
         * @param padding 两端的额外宽度，单位为逻辑像素
         * @return 组件在面板内的矩形，隐藏或未布局时返回空矩形
         */
        function box(cell: Item, padding: real): rect {
            if (!cell?.visible || cell.width <= 0 || !cell.parent) return Qt.rect(0, 0, 0, 0)
            return Qt.rect(gridLeft + cell.x - padding, air, cell.width + padding * 2, 2 * radius)
        }

        // 各段分别绑定原生几何。歌词隐藏时单元宽度为零，不生成占位胶囊
        readonly property rect launcher: box(cells["org.kde.plasma.kickerdash"] ?? null, 3)
        // 标题额外保留首尾图标和文字的内边距
        readonly property rect titleBox: box(cells["org.desktopenhancer.windowtitle"] ?? null, 7)
        // 原时钟与任务图标各自占用一段
        readonly property rect clock: box(glass.clockItem, clockFace.inset)
        // 只读取本屏任务栏过滤后的模型，固定图标和启动中的应用也计入
        readonly property Item taskCell: cells["org.kde.plasma.icontasks"] ?? null
        // 空容器仍可能有极小的正宽度。只有模型明确为空时才收起，兼容尚未完成加载的组件
        readonly property bool tasksEmpty: taskCell?.applet?.tasksModel?.count === 0
        // 遮罩、材质和图标保护区共用同一矩形，空任务栏不再额外增加左右各 5 像素
        readonly property rect tasks: box(tasksEmpty ? null : taskCell, 5)
        // 标记高 3 像素，距玻璃底边 2 像素。多排和过窄的面板保留 Plasma 原生状态。
        readonly property int markerTop: tasks.width > 0 && tasks.height >= 28
            && (taskCell?.applet?.taskList?.rows ?? 1) === 1 ? Math.round(tasks.bottom) - 5 : -1
        // 歌词只在实际播放时出现
        readonly property Item lyricsCell: glass.lyricsPlugins.map(id => cells[id]).find(Boolean) ?? null
        readonly property bool lyricsPlaying: lyricsCell?.applet?.playerSnapshot?.playback === "playing"
        readonly property rect lyrics: box(lyricsCell, 7)
        // 托盘自身已包含折叠箭头。仅合并相邻的显示桌面按钮，兼容反向布局与单独移除组件
        readonly property var systemSections: {
            const tray = box(cells["org.kde.plasma.systemtray"] ?? null, 3)
            const desktop = box(cells["org.kde.plasma.showdesktop"] ?? null, 3)
            if (!tray.width || !desktop.width
                    || Math.max(tray.x, desktop.x) - Math.min(tray.right, desktop.right) > gap)
                return [tray, desktop]
            const left = Math.min(tray.x, desktop.x)
            return [Qt.rect(left, air, Math.max(tray.right, desktop.right) - left, 2 * radius)]
        }

        // 标题改变时从当前帧接续。通知展开只借用空隙，不推动任务图标和托盘
        property real titleEdge: titleBox.right
        Behavior on titleEdge {
            enabled: glass.ready && plate.titleBox.width > 0 && glass.transitionDuration > 0
            NumberAnimation {
                id: titleSlide
                duration: glass.transitionDuration
                easing.type: Easing.OutCubic
            }
        }
        // 标题文字在玻璃揭开期间跟随同一边缘裁剪
        readonly property bool titleMoving: titleSlide.running
        // 给时钟留出固定间距，防止标题收缩与通知展开相遇时叠色
        readonly property real titleRight: clock.width > 0 ? Math.min(titleEdge, capsule.x - gap) : titleEdge
        // 时钟、通知和调节提示复用一块玻璃，右端始终对齐原时钟
        readonly property rect capsule: {
            const overlay = glass.overlay
            if (!overlay || !clock.width) return clock
            const w = Math.max(clock.width, Math.min(clockFace.capacity, overlay.width))
            return Qt.rect(clock.right - w, clock.y, w, clock.height)
        }
        // 按当前帧的几何合并一次遮罩。小屏上各段只在原生边距内收窄
        readonly property var sections: {
            if (!glass.ready || width <= 0 || radius <= 0) return []
            const title = Qt.rect(titleBox.x, air, titleBox.width > 0 ? titleRight - titleBox.x : 0, 2 * radius)
            const boxes = [launcher, title, capsule, tasks, lyrics, ...systemSections]
                .filter(b => b.width > 0).sort((a, b) => a.x - b.x)
            const result = []
            let edge = 1
            for (let i = 0; i < boxes.length; ++i) {
                const b = boxes[i]
                const left = Math.max(edge, b.x)
                const right = Math.min(b.right, i + 1 < boxes.length ? boxes[i + 1].x - 3 : width - 1)
                if (right - left < 2) continue
                result.push(Qt.rect(left, b.y, right - left, b.height))
                edge = right + 3
            }
            return result
        }
        Repeater {
            id: pieces
            model: plate.sections.length
            delegate: Material.LiquidGlass {
                id: section
                required property int index
                // 只更新本段的位置和宽度，段数不变时复用原有绘制对象
                readonly property rect bounds: plate.sections[index] ?? Qt.rect(0, 0, 0, 0)
                x: bounds.x
                y: bounds.y
                width: bounds.width
                height: bounds.height
                radius: Math.min(plate.radius, width / 2, height / 2)
                adaptive: true
                outlined: false
                // 扩展消息时加强弧面明暗，合成器未接管时沿用原有的深色底。
                readonly property bool clockSection: plate.clock.width > 0 && bounds.x === plate.capsule.x
                readonly property bool lyricsSection: plate.lyrics.width > 0 && bounds.x === plate.lyrics.x
                readonly property bool clockHasUnread: clockSection && !glass.overlay && (glass.status?.unread ?? 0) > 0
                readonly property bool clockInhibited: clockSection && !glass.overlay && !clockHasUnread && !!glass.status?.inhibited
                readonly property bool clockActiveState: clockHasUnread || clockInhibited
                readonly property color semanticColor: clockActiveState
                    ? glass.contrastUnreadColor(wallpaperAccent, glass.status?.unreadTone ?? "system", clockInhibited)
                    : "transparent"
                density: glass.alpha + (glass.overlay && clockSection ? 0.13 : 0)
                curveOpacity: refracting ? density * 0.53 : 0
                // 未读按来源并自动避开壁纸主色，免打扰用靛紫磨砂，播放中的歌词给轻氛围底色。
                tint: {
                    if (clockHasUnread)
                        return Qt.alpha(semanticColor, 0.52 + glass.clockPulse * 0.12)
                    if (clockInhibited)
                        return Qt.alpha(semanticColor, 0.40)
                    if (lyricsSection && plate.lyricsPlaying)
                        return Qt.alpha(selectionColor(1, Kirigami.Theme.highlightColor), 0.18)
                    return "transparent"
                }
                Behavior on tint {
                    enabled: glass.transitionDuration > 0
                    ColorAnimation { duration: glass.transitionDuration }
                }
                // 未读/免打扰时补一圈柔和内收宝石边光，避免在相近色壁纸上融底。
                Rectangle {
                    anchors.fill: parent
                    anchors.margins: 1
                    radius: Math.max(0, parent.radius - 1)
                    color: "transparent"
                    border.width: 1
                    border.color: Qt.alpha(Qt.tint(section.semanticColor, "#55ffffff"), 0.44)
                    visible: section.clockActiveState
                    enabled: false
                }
                // 极简形态标记点：不依赖颜色也能瞬间区分是否有未读或专注状态。
                Rectangle {
                    objectName: "unreadDot"
                    x: 5
                    anchors.verticalCenter: parent.verticalCenter
                    width: 5
                    height: 5
                    radius: 2.5
                    color: Qt.tint(section.semanticColor, "#90ffffff")
                    border.width: 1
                    border.color: Qt.alpha("#081018", 0.35)
                    visible: section.clockActiveState && section.width >= 60
                    enabled: false
                    scale: visible ? 1 : 0
                    Behavior on scale {
                        enabled: glass.transitionDuration > 0
                        NumberAnimation { duration: 180; easing.type: Easing.OutBack }
                    }
                }
                texture: strip.status === Image.Ready ? strip : null
            }
        }
        PanelLens {
            id: lens
            area: glass.panel
            // 优先观察本屏窗口的移动事件，避免在托盘上方加一层会抢走日历悬停的组件。
            pointerSource: glass.backdrop?.enabled ? glass.backdrop : null
            tracking: glass.ready
            // 指针移出或经过空隙时留在上一段，原地淡出
            property Item lastSection: null
            parent: lastSection ?? plate
            // 仅移动一个光斑。命中判断与底图共用逻辑坐标，不向应用图标转发事件
            // 合成器接管时不在强染色胶囊（未读/免打扰）上叠加白光斑，避免亮壁纸下误判为白字反色产生花斑；
            // 播放歌词的轻氛围染色（a <= 0.25）保留悬停光斑。
            readonly property Item hoveredSection: {
                if (!position) return null
                const index = plate.sections.findIndex(box => position.x >= box.x && position.x < box.right
                    && position.y >= box.y && position.y < box.bottom)
                const section = index >= 0 && index < pieces.count ? pieces.itemAt(index) : null
                return section && !(Ambient.Optics.registered && section.tint.a > 0.25) ? section : null
            }
            onHoveredSectionChanged: {
                if (hoveredSection) lastSection = hoveredSection
                else if (Ambient.Optics.registered && lastSection?.tint?.a > 0.25) lastSection = null
            }
        }
    }
}
