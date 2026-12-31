import QtQuick
import QtQuick.Layouts
import QtTest
import "../plasmoids/org.desktopenhancer.windowtitle/contents/ui" as Panel
import "../plasmoids/org.desktopenhancer.windowtitle/contents/ui/core" as Core

Item {
    id: screen
    width: 800
    height: 56
    property var panelMask: "stock"
    property point floatingTranslucentItemOffset: Qt.point(8, 8)
    property real topShadowMargin: 5
    property real bottomShadowMargin: 6
    QtObject {
        id: iconApi
        function publishTrayIcons(boxes) {}
    }
    Rectangle {
        id: wallpaper
        anchors.fill: parent
        z: -2
        color: "#ffca6e"
    }
    Item {
        id: frame
        property string imagePath: "widgets/panel-background"
        opacity: 0.7
    }
    // 用可压缩的原生间隔模拟长标题和任务数变化。
    component Gap: Item {
        property var applet: ({plasmoid: {pluginName: "org.kde.plasma.panelspacer"}})
        Layout.fillWidth: true
        Layout.minimumWidth: 0
        implicitHeight: 24
    }
    Item {
        id: content
        anchors.fill: parent
        anchors.margins: 8
    }
    Item {
        id: host
        parent: content
        anchors.fill: parent
        Item {
            anchors.fill: parent
            GridLayout {
                id: row
                anchors.fill: parent
                columnSpacing: 7
                Item {
                    id: titleCell
                    property var applet: ({plasmoid: {pluginName: "org.desktopenhancer.windowtitle"}})
                    implicitWidth: 140
                    implicitHeight: 28
                    Text {
                        id: titleText
                        x: 40
                        text: "CatCursor"
                        font.pixelSize: 15
                        font.styleName: "Regular"
                        renderType: Text.QtRendering
                    }
                }
                Gap { id: leftGap }
                Item {
                    id: clock
                    property var applet: ({plasmoid: {
                        pluginName: "org.kde.plasma.digitalclock",
                        configuration: {dateFormat: "custom", customDateFormat: "ddd"}
                    }})
                    Layout.topMargin: 9
                    implicitWidth: 112
                    implicitHeight: 24
                    // 与 Plasma 的单行布局一致，日期独立于时间和时区的网格。
                    Item {
                        id: compactClock
                        objectName: "digital-clock-compactrepresentation"
                        anchors.fill: parent
                        Item {
                            anchors.fill: parent
                            Text {
                                id: weekday
                                text: "周日"
                                height: clock.height
                                fontSizeMode: Text.VerticalFit
                                font.pixelSize: clock.height + 5
                            }
                            Grid {
                                x: 32
                                Text {
                                    id: timeText
                                    text: "15:15"
                                    color: "red"
                                    width: 80
                                    height: clock.height
                                    fontSizeMode: Text.VerticalFit
                                    font.pixelSize: clock.height + 5
                                }
                            }
                        }
                    }
                    MouseArea { id: calendar; anchors.fill: parent; hoverEnabled: true }
                }
                Item {
                    id: dock
                    property QtObject applet: QtObject {
                        property var plasmoid: ({pluginName: "org.kde.plasma.icontasks"})
                        property QtObject taskList: QtObject { property int rows: 1 }
                        // 本屏可见的任务数量，包含固定的启动图标
                        property QtObject tasksModel: QtObject { property int count: 1 }
                    }
                    implicitWidth: 116
                    implicitHeight: 28
                }
                Gap { id: rightGap }
                Item {
                    id: lyrics
                    property QtObject applet: QtObject {
                        property var plasmoid: ({pluginName: "com.zlx.lxpanellyrics"})
                        property bool contentVisible: false
                        property var playerSnapshot: ({playback: "paused"})
                    }
                    implicitWidth: applet.contentVisible ? 74 : 0
                    implicitHeight: 24
                }
                Item {
                    id: tray
                    property var applet: ({plasmoid: {pluginName: "org.kde.plasma.systemtray"}, visibleLayout: trayIcons})
                    implicitWidth: trayIcons.width + 26
                    implicitHeight: 28
                    Text { id: trayText; text: "EN"; renderType: Text.QtRendering; font.styleName: "Regular" }
                    GridView {
                        id: trayIcons
                        x: 2
                        width: count * cellWidth
                        height: 28
                        cellWidth: 34
                        cellHeight: 28
                        model: 2
                        delegate: Item {
                            required property int index
                            property var model: ({itemType: index === 0 ? "StatusNotifier" : "Plasmoid"})
                            width: 34
                            height: 28
                        }
                    }
                    Item { id: arrow; property int arrowAnimationDuration: 100; x: trayIcons.width + 4; width: 22; height: 28 }
                }
                Item {
                    id: desktopButton
                    property var applet: ({plasmoid: {pluginName: "org.kde.plasma.showdesktop"}})
                    implicitWidth: 32
                    implicitHeight: 28
                }
            }
            Item {
                id: statusMock
                objectName: "messageIslandClock"
                property Item preview: message
                property int unread: 0
                property string unreadTone: "system"
                property bool inhibited: false
            }
            Item {
                id: message
                property real progress: 0
                visible: progress > 0
                width: clock.width + 28 + 85 * progress
                height: 34
                x: clock.x + clock.width + 14 - width
                y: 3
            }
        }
    }
    Core.WindowTitle { id: model; glassEnabled: true }
    SignalSpy { id: calendarClicks; target: calendar; signalName: "clicked" }
    Panel.PanelGlass {
        id: glass
        grid: row
        panel: screen
        title: model
        inset: 2
        alpha: 0.54
    }
    TestCase {
        name: "PanelGlass"
        when: windowShown

        Component {
            id: compactApplet
            Item {
                property var plasmoid: ({pluginName: "org.kde.plasma.digitalclock"})
                Item {}
            }
        }
        Component {
            id: nativeMark
            Item { property string imagePath: "widgets/tabbar"; width: 80; height: 34 }
        }
        Component {
            id: trayMark
            Item {
                property string imagePath: "widgets/tabbar"
                property Item highlightedItem
                width: tray.width
                height: tray.height
            }
        }
        Component {
            id: traySelection
            Panel.TraySelection {
                grid: trayIcons
                panel: screen
                duration: 125
                popup: QtObject { property bool visible: true }
                backdrop: QtObject {
                    property int changes: 0
                    property int center: -1
                    property int ms: -1
                    function publishTrayLink(win, x, duration) {
                        ++changes
                        center = win ? x : -1
                        ms = duration
                    }
                }
            }
        }
        /**
         * 首次落位、展开箭头和连续换页各发一次目标。原生高亮动画和悬停不发送新目标。
         */
        function test_trayLink() {
            failOnWarning(/setRunning.*non-root/)
            // 1. 预先选中网格项目，第一次打开不应从屏幕左侧飞入。
            const mark = createTemporaryObject(trayMark, tray)
            const slot = trayIcons.itemAtIndex(1)
            mark.highlightedItem = slot
            const line = createTemporaryObject(traySelection, tray, {indicator: mark})
            const state = line.backdrop
            tryCompare(state, "center", Math.round(slot.mapToItem(screen, slot.width / 2, 0).x))
            compare(state.ms, 0)
            // 2. 即使原生底线覆盖整个托盘，真实入口仍是箭头。短时间反向不排队。
            mark.highlightedItem = tray
            tryCompare(state, "center", Math.round(arrow.mapToItem(screen, arrow.width / 2, 0).x))
            compare(state.ms, 125)
            mark.x += 14
            mark.highlightedItem = slot
            tryCompare(state, "changes", 3)
            tryCompare(line, "x", slot.mapToItem(tray, slot.width / 2, 0).x - line.width / 2)
            compare(state.changes, 3)
            // 3. 弹窗消失后清空，禁用动画时再次展开仍能直接定位。
            line.popup.visible = false
            tryCompare(state, "center", -1)
            line.duration = 0
            line.popup.visible = true
            tryCompare(state, "changes", 5)
            compare(state.ms, 0)
        }

        /**
         * 标题和时钟匹配 Medium 字形，保留原有字号绑定和托盘文字，退出玻璃模式时解除接管。
         */
        function test_panelFont() {
            tryCompare(glass, "ready", true)
            for (const label of [titleText, timeText]) {
                compare(label.font.family, Qt.application.font.family)
                compare(label.font.styleName, "Medium")
                compare(label.font.weight, Font.Medium)
                // 在桌面确实配置了 Medium 字形时，额外核对 Qt 最终使用的字体，防止静默回退
                if (Qt.application.font.styleName === "Medium") {
                    compare(label.fontInfo.family, Qt.application.font.family)
                    compare(label.fontInfo.styleName, "Medium")
                    compare(label.fontInfo.weight, Font.Medium)
                }
                compare(label.renderType, Text.NativeRendering)
            }
            compare(titleText.font.pixelSize, 15)
            compare(trayText.renderType, Text.QtRendering)
            compare(trayText.font.styleName, "Regular")
            const previousInset = glass.inset
            try {
                glass.inset = 2
                compare(timeText.font.pixelSize, 19)
                glass.inset = 1
                compare(timeText.font.pixelSize, 17)
                glass.enabled = false
                tryCompare(titleText, "renderType", Text.QtRendering)
                compare(titleText.font.styleName, "Regular")
                compare(timeText.font.pixelSize, clock.height + 5)
            } finally {
                glass.inset = previousInset
                glass.enabled = true
            }
            tryCompare(timeText, "renderType", Text.NativeRendering)
        }

        /**
         * 跳秒、切换面板高度和退出玻璃模式时，校验时间层次、原生宽度和回退字色。
         */
        function test_clockDigits() {
            tryCompare(glass, "ready", true)
            const previousInset = glass.inset
            const originalWidth = timeText.width
            const originalName = compactClock.objectName
            try {
                // 1. 时分与秒数共用原计时，切换数字时基线和任务位置保持不动。
                glass.inset = 2
                compare(weekday.font.pixelSize, 15)
                verify(weekday.color.a > 0.8 && weekday.color.a < 1)
                const digits = findChild(timeText, "panelClockDigits")
                verify(digits)
                verify(!digits.visible)
                timeText.text = "14:38:35"
                tryCompare(digits, "visible", true)
                compare(timeText.color.a, 0)
                const minutes = digits.children[0]
                const seconds = digits.children[1]
                compare(minutes.text, "14:38")
                compare(seconds.text, ":35")
                compare(minutes.font.pixelSize, 18)
                compare(seconds.font.pixelSize, 14)
                verify(seconds.color.a >= 0.75 && seconds.color.a < 1)
                const start = digits.x
                const taskStart = dock.x
                timeText.text = "14:38:59"
                tryCompare(seconds, "text", ":59")
                compare(digits.x, start)
                compare(dock.x, taskStart)
                compare(minutes.y + minutes.baselineOffset, seconds.y + seconds.baselineOffset)
                // 2. 小屏保留字号层次。格式未知、空间不足或停用时恢复原生排版。
                glass.inset = 1
                compare(weekday.font.pixelSize, 14)
                compare(minutes.font.pixelSize, 16)
                compare(seconds.font.pixelSize, 13)
                timeText.text = "2:38:59 PM"
                tryCompare(digits, "visible", false)
                compare(timeText.color.a, 1)
                timeText.text = "14:39:00"
                tryCompare(digits, "visible", true)
                timeText.width = 20
                tryCompare(digits, "visible", false)
                compare(timeText.color.a, 1)
                timeText.width = originalWidth
                tryCompare(digits, "visible", true)
                compactClock.objectName = "unknown"
                tryCompare(digits, "visible", false)
                compare(timeText.color.a, 1)
                compare(weekday.font.pixelSize, 17)
                compactClock.objectName = originalName
                tryCompare(digits, "visible", true)
                glass.enabled = false
                tryCompare(timeText, "color", Qt.color("red"))
                compare(weekday.font.pixelSize, clock.height + 5)
            } finally {
                compactClock.objectName = originalName
                timeText.text = "15:15"
                timeText.width = originalWidth
                glass.inset = previousInset
                glass.enabled = true
            }
        }

        /**
         * 两种顶栏高度都只让运行标记参与玻璃变色。
         */
        function test_taskInkLane() {
            // 1. 图标仍受保护，只有靠下的运行标记交给玻璃自适应字色。
            const plate = glass.surface
            const original = glass.backdrop
            const height = screen.height
            try {
                glass.backdrop = iconApi
                for (const size of [40, 34]) {
                    screen.height = size
                    glass.inset = size === 40 ? 2 : 1
                    tryCompare(plate, "markerTop", size === 40 ? 32 : 27)
                    compare(glass.protectedIcons.length, glass.trayIcons.length + 4)
                    compare(glass.protectedIcons[0], Math.floor(plate.tasks.x))
                    compare(glass.protectedIcons[3], plate.markerTop)
                    compare(glass.iconAreas.z, glass.iconAreas.w)
                }
                // 2. 多排任务或无矩形接口时，保留整组图标原色。
                dock.applet.taskList.rows = 2
                compare(plate.markerTop, -1)
                compare(glass.protectedIcons.length, glass.trayIcons.length)
                verify(glass.iconAreas.w > glass.iconAreas.z)
                dock.applet.taskList.rows = 1
                glass.backdrop = null
                verify(glass.iconAreas.w > glass.iconAreas.z)
            } finally {
                dock.applet.taskList.rows = 1
                glass.backdrop = original
                screen.height = height
                glass.inset = 2
            }
        }

        /**
         * 托盘图标增减、位置互换和隐藏时，系统符号不能继承应用的豁免区域。
         */
        function test_trayIcons() {
            tryVerify(() => glass.trayIcons.length === 4)
            const first = trayIcons.itemAtIndex(0)
            const next = trayIcons.itemAtIndex(1)
            verify(first && next)
            try {
                compare(glass.trayIcons[0], Math.round(first.mapToItem(screen, 0, 0).x))
                compare(glass.trayIcons[1], Math.round(first.mapToItem(screen, 0, 0).y))
                compare(glass.trayIcons[2], 34)
                compare(glass.trayIcons[3], 28)
                first.model = { itemType: "StatusNotifier", IconName: "network-symbolic" }
                tryVerify(() => glass.trayIcons.length === 0)
                next.model = { itemType: "BackgroundApp" }
                tryVerify(() => glass.trayIcons[0] === Math.round(next.mapToItem(screen, 0, 0).x))
                tray.visible = false
                tryVerify(() => glass.trayIcons.length === 0)
            } finally {
                tray.visible = true
                first.model = { itemType: "StatusNotifier" }
                next.model = { itemType: "Plasmoid" }
            }
        }

        function test_lateIndicator() {
            // 1. 还原轮播桌面启动时先创建容器、再创建原生页签的顺序。
            failOnWarning(/Binding loop detected for property "indicator"/)
            const original = clock.applet
            const applet = createTemporaryObject(compactApplet, screen)
            const box = applet.children[0]
            try {
                clock.applet = applet
                const mark = createTemporaryObject(nativeMark, box)
                tryVerify(() => box.children.some(item => item.indicator === mark))
                // 2. 标记重建时移除旧底线，面板退出时交还原生显示。
                mark.destroy()
                tryVerify(() => box.children.length === 0)
                const next = createTemporaryObject(nativeMark, box)
                tryVerify(() => box.children.some(item => item.indicator === next))
                clock.applet = original
                tryVerify(() => box.children.length === 1)
                verify(next.visible)
            } finally {
                clock.applet = original
            }
        }

        function test_independentSections() {
            // 1. 标题、时钟和任务保持分段，系统托盘、折叠箭头与显示桌面共用最后一段。
            const plate = glass.surface
            tryVerify(() => plate.sections.length === 4 && !plate.titleMoving)
            const px = v => Math.floor((v + 0.5) * screen.Window.window.devicePixelRatio)
            const shot = grabImage(screen)
            const sections = plate.sections
            for (let i = 0; i < sections.length; ++i) {
                const box = sections[i]
                const center = px(box.x + box.width / 2)
                // 从文字下方取样，避免把不同字体在中线处的笔画误判为玻璃底色
                const sampleY = px(box.bottom - 5)
                verify(shot.red(center, sampleY) < 185)
                // 在纯色壁纸上，柔光应连续过渡，外沿与内侧不能再出现一亮一暗的线。
                for (const edge of [box.y, box.bottom - 1]) {
                    const inside = edge === box.y ? edge + 1 : edge - 1
                    verify(Math.abs(shot.blue(center, px(edge)) - shot.blue(center, px(inside))) < 20)
                }
                if (i === 0) continue
                const left = sections[i - 1].right
                verify(box.x - left >= 3)
                verify(shot.red(px((left + box.x) / 2), sampleY) > 245)
            }
            compare(sections[1], plate.clock)
            compare(sections[2], plate.tasks)
            verify(sections[3].x <= tray.mapToItem(plate, 0, 0).x)
            verify(sections[3].right >= desktopButton.mapToItem(plate, desktopButton.width, 0).x)

            // 2. 托盘收缩只改变系统区宽度，移除独立组件不会留下空背景。
            trayIcons.model = 1
            tryVerify(() => plate.sections.length === 4 && plate.sections[3].width === sections[3].width - trayIcons.cellWidth)
            trayIcons.model = 2
            tryVerify(() => plate.sections[3].width === sections[3].width)
            desktopButton.visible = false
            tryVerify(() => plate.sections.length === 4 && plate.sections[3].width < sections[3].width)
            tray.visible = false
            tryVerify(() => plate.sections.length === 3)
            desktopButton.visible = true
            tray.visible = true
            tryVerify(() => plate.sections.length === 4 && plate.sections[3].width === sections[3].width)

            // 3. 空隙很小时标题只露出可用部分，消息和时钟始终与任务组分开。
            leftGap.Layout.maximumWidth = 1
            message.progress = 1
            tryVerify(() => plate.sections[1].x >= plate.sections[0].right + 4)
            verify(plate.sections[2].x > plate.sections[1].right)
            message.progress = 0
            leftGap.Layout.maximumWidth = Infinity
        }

        function test_wallpaperThroughGlass() {
            // 1. 最大化后仍然能分辨两张壁纸的颜色，避免回到接近不透明的黑底。
            tryVerify(() => !glass.surface.titleMoving)
            const px = Math.floor(28.5 * screen.Window.window.devicePixelRatio)
            glass.alpha = 0.59
            tryVerify(() => grabImage(screen).red(px, px) < 123)
            const warm = grabImage(screen).red(px, px)
            wallpaper.color = "#3b386a"
            tryVerify(() => warm - grabImage(screen).red(px, px) > 70)

            // 2. 纯灰壁纸经过共享玻璃后仍保持中性，允许各通道有一级取整误差。
            wallpaper.color = "#808080"
            tryVerify(() => {
                const shot = grabImage(screen)
                const channels = [shot.red(px, px), shot.green(px, px), shot.blue(px, px)]
                return Math.min(...channels) > 30 && Math.max(...channels) - Math.min(...channels) <= 1
            })
            wallpaper.color = "#ffca6e"
            glass.alpha = 0.54
        }

        function test_continuousMotion() {
            // 1. 切换标题时布局先到位，背景中途反向从当前帧开始。
            const plate = glass.surface
            tryCompare(titleCell, "x", 8)
            tryVerify(() => plate.sections.length === 4 && !plate.titleMoving && plate.titleRight === plate.titleBox.right)
            const origin = plate.titleRight
            glass.transitionDuration = 360
            titleCell.implicitWidth += 100
            tryVerify(() => plate.titleRight > origin && plate.titleRight < origin + 100)
            compare(titleCell.width, 240)
            const midway = plate.titleRight
            titleCell.implicitWidth = 140
            tryCompare(titleCell, "width", 140)
            verify(plate.titleRight <= midway + 30)
            tryCompare(plate, "titleRight", origin)

            // 2. 禁用动画后立即使用新尺寸，不产生拖尾。
            glass.transitionDuration = 0
            titleCell.implicitWidth += 100
            tryVerify(() => plate.titleRight === origin + 100)
            compare(plate.titleMoving, false)
            titleCell.implicitWidth = 140
            tryCompare(plate, "titleRight", origin)
            glass.transitionDuration = 150
        }

        function test_overlay() {
            // 1. 消息向左展开时玻璃跟随，原时钟淡出，任务侧的端点保持不变。
            const plate = glass.surface
            tryVerify(() => plate.sections.length === 4 && !plate.titleMoving)
            const origin = plate.sections[1]
            const right = origin.x + origin.width
            message.progress = 1
            tryCompare(clock, "opacity", 0)
            verify(plate.sections[1].x < origin.x)
            compare(plate.sections[1].x, plate.capsule.x)
            compare(plate.sections[1].x + plate.sections[1].width, right)

            // 2. 消息收起时恢复原时钟和弧面。
            message.progress = 0
            tryCompare(clock, "opacity", 1)
            compare(plate.sections[1], origin)
        }

        function test_panelPointerWithoutPowerService() {
            // 1. 电源服务不可用时，启用顶栏即可从本屏窗口收到悬停位置。
            const probe = createTemporaryObject(pointerSource, screen)
            verify(probe)
            glass.backdrop = probe
            try {
                mouseMove(calendar, 32, 10)
                const lens = findChild(glass.surface, "panelGlassLens")
                tryVerify(() => !!probe.pointerPosition)
                tryCompare(lens, "opacity", 1)
                compare(lens.parent.x, glass.surface.clock.x)

                // 2. 停用后清空旧位置，移动指针也不会重新订阅。
                probe.enabled = false
                mouseMove(screen, 1, 1)
                verify(!probe.pointerPosition)
            } finally {
                glass.backdrop = null
            }
        }

        Component {
            id: pointerSource
            Core.PanelBackdrop { panel: screen.Window.window; enabled: true }
        }

        function test_sharedHover() {
            // 1. 时钟收到鼠标事件时，背景仍可显示高光。
            const plate = glass.surface
            const lens = findChild(plate, "panelGlassLens")
            calendarClicks.clear()
            mouseMove(calendar, 40, 10)
            tryCompare(lens, "opacity", 1)
            verify(calendar.containsMouse)
            mouseClick(calendar, 40, 10)
            compare(calendarClicks.count, 1)
            compare(lens.parent.x, plate.clock.x)

            // 2. 系统区内图标之间高光不断，离开整段后才淡出。
            mouseMove(trayIcons, 51, 14)
            tryVerify(() => lens.parent.x === plate.sections[3].x)
            const systemGlass = lens.parent
            mouseMove(trayIcons, 34, 14)
            compare(lens.parent, systemGlass)
            verify(lens.hoverPoint !== null)
            mouseMove(desktopButton, 16, 14)
            compare(lens.parent, systemGlass)
            verify(lens.hoverPoint !== null)
            mouseMove(plate, plate.sections[3].x - 3, 28)
            tryCompare(lens, "visible", false)
            trayIcons.model = 1
            tryVerify(() => plate.sections.length === 4 && trayIcons.count === 1)
            mouseMove(calendar, 20, 12)
            tryCompare(lens, "opacity", 1)
            compare(lens.parent.x, plate.clock.x)
            trayIcons.model = 2
            mouseMove(screen, 0, 0)
            tryCompare(lens, "visible", false)
        }

        function test_emptyTasks() {
            // 1. 空任务栏仍可能保留非零宽度，玻璃、模糊和图标保护区都应随最后一个图标消失。
            const plate = glass.surface
            const tasks = dock.applet.tasksModel
            tryVerify(() => plate.sections.length === 4 && !plate.titleMoving)
            const original = dock.implicitWidth
            try {
                for (const inset of [2, 1]) {
                    glass.inset = inset
                    tasks.count = 0
                    dock.implicitWidth = 1
                    tryCompare(dock, "width", 1)
                    compare(plate.tasks.width, 0)
                    compare(plate.sections.length, 3)
                    compare(plate.sections[1], plate.clock)
                    compare(glass.iconAreas.z, glass.iconAreas.w)
                    compare(dock.Layout.leftMargin, 0)
                    compare(dock.Layout.rightMargin, 0)

                    // 2. 第一枚任务图标出现后恢复对应面板的间距和完整背景。
                    tasks.count = 1
                    dock.implicitWidth = original
                    tryCompare(dock, "width", original)
                    compare(plate.sections.length, 4)
                    compare(plate.sections[2], plate.tasks)
                    compare(plate.tasks.width, original + 10)
                    compare(dock.Layout.leftMargin, inset === 2 ? 12 : 9)
                    compare(dock.Layout.rightMargin, 8)
                }
            } finally {
                tasks.count = 1
                dock.implicitWidth = original
                glass.inset = 2
            }
        }

        function test_lyricsSpace() {
            // 歌词没有内容时宽度和两侧留白都应归零，恢复播放后只加一次边距。
            for (const shown of [false, true, false]) {
                lyrics.applet.contentVisible = shown
                tryCompare(lyrics, "width", shown ? 74 : 0)
                compare(lyrics.Layout.leftMargin, shown ? 13 : 0)
                compare(lyrics.Layout.rightMargin, shown ? 10 : 0)
            }
        }

        function test_statusAndLyricsTint() {
            const plate = glass.surface
            lyrics.applet.playerSnapshot = ({playback: "playing"})
            lyrics.applet.contentVisible = true
            tryCompare(lyrics, "width", 74)
            tryVerify(() => plate.sections.length === 5)
            const clockIdx = plate.sections.findIndex(b => b.x === plate.capsule.x)
            const lyricsIdx = plate.sections.findIndex(b => b.x === plate.lyrics.x)
            verify(clockIdx >= 0 && lyricsIdx >= 0)
            const repeater = plate.children.find(c => c.count === plate.sections.length && typeof c.itemAt === "function")
            verify(repeater)
            tryVerify(() => Math.abs(repeater.itemAt(lyricsIdx).tint.a - 0.18) < 0.02)

            statusMock.unreadTone = "chat"
            statusMock.unread = 2
            const clockSection = repeater.itemAt(clockIdx)
            tryVerify(() => clockSection.tint.a > 0.4)

            // 验证色相避让：暖棕壁纸下聊天色自动避开暖色，蓝色壁纸下系统色自动避开蓝色。
            const hueDist = (a, b) => Math.min(Math.abs(a - b), 360 - Math.abs(a - b))
            const warmBg = Qt.color("#976331")
            const chatOnWarm = glass.contrastUnreadColor(warmBg, "chat", false)
            verify(hueDist(chatOnWarm.hslHue * 360, warmBg.hslHue * 360) >= 65)
            const blueBg = Qt.color("#2a6fd6")
            const sysOnBlue = glass.contrastUnreadColor(blueBg, "system", false)
            verify(hueDist(sysOnBlue.hslHue * 360, blueBg.hslHue * 360) >= 65)

            statusMock.unreadTone = "system"
            statusMock.unread = 1
            tryVerify(() => clockSection.tint.a > 0.4)

            statusMock.unread = 0
            statusMock.inhibited = true
            tryVerify(() => Math.abs(clockSection.tint.a - 0.38) < 0.02)

            statusMock.inhibited = false
            tryVerify(() => clockSection.tint.a === 0)
            lyrics.applet.contentVisible = false
            lyrics.applet.playerSnapshot = ({playback: "paused"})
            tryCompare(lyrics, "width", 0)
        }

        function test_unreadHoverSuppressesLens() {
            const plate = glass.surface
            const lens = findChild(plate, "panelGlassLens")
            verify(lens)
            tryVerify(() => plate.sections.length >= 3)
            const clockIdx = plate.sections.findIndex(b => b.x === plate.capsule.x)
            verify(clockIdx >= 0)
            const repeater = plate.children.find(c => c.count === plate.sections.length && typeof c.itemAt === "function")
            verify(repeater)
            const clockSection = repeater.itemAt(clockIdx)

            try {
                // 1. 无未读时悬停时钟，光斑正常挂在时钟段上。
                mouseMove(calendar, 32, 10)
                tryCompare(lens, "opacity", 1)
                compare(lens.parent.x, plate.clock.x)

                // 2. 移开指针后淡出。
                mouseMove(screen, 0, 0)
                tryCompare(lens, "opacity", 0)

                // 3. 新未读到达后，即使未悬停，光斑也必须立即脱离时钟段。
                statusMock.unread = 2
                tryVerify(() => lens.parent === plate)
                tryVerify(() => clockSection.tint.a >= 0.48)
                const baseAlpha = clockSection.tint.a

                // 4. 悬停未读时钟：光斑保持隐藏，底色整段均匀微亮。
                mouseMove(calendar, 32, 10)
                tryVerify(() => clockSection.pointerInside)
                compare(lens.parent, plate)
                compare(lens.opacity, 0)
                verify(!lens.visible)
                tryVerify(() => clockSection.tint.a > baseAlpha + 0.05)
            } finally {
                statusMock.unread = 0
                mouseMove(screen, 0, 0)
                tryCompare(lens, "visible", false)
            }
        }

        function test_geometryAndRestore() {
            tryCompare(glass, "ready", true)
            compare(frame.opacity, 0)
            compare(row.columnSpacing, 0)
            compare(host.anchors.leftMargin, -2)
            compare(host.anchors.topMargin, 2)
            compare(clock.Layout.topMargin, 4)
            compare(clock.Layout.leftMargin, 14)
            compare(timeText.color, "#ffffff")
            compare(timeText.style, Text.Raised)
            compare(timeText.styleColor, "#90091626")
            verify(screen.panelMask !== "stock")
            glass.inset = 1
            compare(clock.Layout.topMargin, 3)
            compare(clock.Layout.leftMargin, 12)
            glass.enabled = false
            tryCompare(frame, "opacity", 0.7)
            compare(timeText.color, "#ff0000")
            compare(timeText.style, Text.Normal)
            compare(row.columnSpacing, 7)
            compare(host.anchors.leftMargin, 0)
            compare(clock.Layout.topMargin, 9)
            compare(screen.panelMask, "stock")
            compare(screen.topShadowMargin, 5)
            compare(screen.bottomShadowMargin, 6)
            glass.enabled = true
            tryCompare(frame, "opacity", 0)
        }
    }
}
