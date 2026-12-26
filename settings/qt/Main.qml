pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import "../../glass" as Material

ApplicationWindow {
    id: app
    required property var backend
    width: 864
    height: 648
    minimumWidth: 750
    minimumHeight: 560
    visible: true
    title: qsTr("桌面增强设置")
    color: "transparent"
    readonly property color accent: "#9cebcf"
    readonly property color selected: surface.selectionColor(1, accent)
    readonly property color primary: "#f5f8ff"
    readonly property color secondary: "#cfdae9"
    // 整个窗口只申请一个模糊区域。等后端确认开关后再切换，草稿不影响桌面。
    background: Material.LiquidGlass {
        id: surface
        radius: 0
        outlined: false
        glint: 0.5
        blurWindow: Qt.platform.pluginName === "wayland" && Qt.resolvedUrl(".").toString().startsWith("file:")
        settled: app.saved?.blur ?? false
        density: frosted && settled ? 0.84 : 0.97
    }
    // 侧栏和设置分组只叠加柔光，不重复染深底色或申请窗口模糊。
    component InsetGlass: Material.LiquidGlass {
        outlined: false
        glint: 0.45
        radius: 16
        color: "#10ffffff"
        Behavior on color {
            enabled: Kirigami.Units.shortDuration > 0
            ColorAnimation { duration: Kirigami.Units.shortDuration }
        }
    }
    /**
     * 已读快照用于保存前校验。草稿单独维护，切换分组时保留。
     */
    property var saved: null
    property var draft: null
    property bool busy: false
    property string errorText: ""
    property int page: 0
    readonly property bool dirty: JSON.stringify(saved) !== JSON.stringify(draft)
    readonly property var pages: [
        {title:"窗口与布局", icon:"M4 4h16v16H4zM4 9h16M11 9v11", sub:"调整屏幕边缘、平铺和跨屏行为", rows:[
            ["tiling","悬浮分屏","为相邻窗口留出间距，鼠标靠近时显示分隔条"],
            ["fit_margins","自动修正边距","把接近铺满屏幕的窗口收回工作区内"],
            ["follow_pointer","鼠标跟随移屏","使用 Meta + Shift + 方向键时将指针移到窗口中心"],
            ["raise_on_move","移屏后置前","仅在目标窗口被遮挡时调整层级"]
        ]},
        {title:"顶部面板", icon:"M3 5h18v14H3zM3 10h18M11 7.5h2", sub:"保留两块屏幕各自的面板布局", rows:[
            ["show_title","分屏窗口标题","分别显示每块屏幕当前桌面上最近使用的窗口"],
            ["message_island","消息灵动岛","主屏时钟显示消息预览，关闭后使用系统通知"],
            ["blur","背景模糊","控制 KDE 全局毛玻璃效果，包括顶栏与消息中心"]
        ]},
        {title:"窗口动画", icon:"M13 2L10 9L3 12L10 15L13 22L16 15L22 12L16 9ZM3 3v4M1 5h4", sub:"顶栏神灯和四项装饰动画可独立设置", rows:[
            ["magiclamp","顶栏神灯","从顶栏图标展开被遮挡的窗口，最小化和还原沿同一路径播放"],
            ["draginset","拖动微倾","拖动时轻微收缩，随横向速度倾斜，停下回正，松开恢复大小"],
            ["screenpass","跨屏接力","快捷键移屏时平滑过渡，手动拖过屏幕交界时轻微提亮"],
            ["softfocusrise","焦点提亮","获得焦点的窗口短暂提亮"],
            ["wallfocus","壁纸景深","打开首个窗口或关闭最后一个窗口时短暂柔化壁纸"]
        ]},
        {title:"节能", icon:"M3 12v-5h15v10H3zM21 10v4M6 10v4M9 10v4", sub:"仅在供电或全屏状态变化时调整动画", rows:[
            ["battery_saver","电池供电时节能","接回电源后按当前设置恢复动画"],
            ["fullscreen_saver","前台全屏时节能","适用于全屏游戏、视频和演示"]
        ]}
    ]
    /**
     * 更新单个字段，替换草稿以触发预览重绘。
     * @param key 配置名
     * @param value 已由控件限定范围的新值
     */
    function edit(key, value) {
        const next = JSON.parse(JSON.stringify(draft))
        if (key in next.options) next.options[key] = value
        else next[key] = value
        draft = next
        errorText = ""
    }
    /**
     * 读取或保存期间禁用编辑，避免重复提交。
     * @param save 为真时附带原始快照和新设置
     */
    function request(save) {
        busy = true
        errorText = ""
        backend.request(save ? {expected:saved, next:draft} : {})
    }
    Component.onCompleted: request(false)
    onClosing: event => { event.accepted = !busy }
    Connections {
        target: app.backend
        function onCompleted(values, error) {
            // 1. 失败时保留草稿，允许重试或重新读取当前设置。
            app.busy = false
            app.errorText = error
            if (error) return
            // 2. 以后端回读的有效配置作为下一次比较基准。
            app.saved = values
            app.draft = values
        }
    }
    // 内置线框图标，不依赖系统主题是否提供对应文件。
    component LineIcon: Image {
        required property string drawing
        property color ink: app.secondary
        sourceSize.width: 48
        sourceSize.height: 48
        source: "data:image/svg+xml;charset=utf-8," + encodeURIComponent(
            '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24"><path stroke="' + ink +
            '" fill="none" stroke-width="1.75" stroke-linejoin="round" stroke-linecap="round" d="' + drawing + '"/></svg>')
    }
    component ActionButton: Button {
        property bool primaryAction: false
        padding: 10
        horizontalPadding: 20
        opacity: enabled ? 1 : 0.48
        background: InsetGlass {
            radius: height / 2
            border.width: parent.visualFocus ? 1 : 0
            border.color: parent.visualFocus ? "white" : "transparent"
            color: parent.primaryAction ? (parent.hovered ? "#aff2d9" : app.accent)
                                        : (parent.hovered ? "#35e4f4ff" : "#1ee4f4ff")
        }
        contentItem: Text {
            color: parent.primaryAction ? "#15382e" : app.primary
            font.pixelSize: 14
            text: parent.text
            horizontalAlignment: Text.AlignHCenter
        }
    }
    RowLayout {
        anchors.fill: parent
        spacing: 0
        InsetGlass {
            Layout.preferredWidth: 192
            Layout.fillHeight: true
            radius: 0
            color: "#0cffffff"
            // 高光跟随选中按钮的实际位置，不参与布局，连续切换从当前帧继续。
            InsetGlass {
                readonly property Item current: navItems.count > app.page ? navItems.itemAt(app.page) : null
                enabled: false
                visible: !!current
                x: navigation.x + (current?.x ?? 0)
                y: navigation.y + (current?.y ?? 0)
                width: current?.width ?? 0
                height: current?.height ?? 0
                radius: 14
                glint: 0.65
                color: selectionColor(1, "#384cc69f")
                Behavior on y {
                    enabled: app.visible && Kirigami.Units.shortDuration > 0
                    NumberAnimation { duration: Kirigami.Units.shortDuration; easing.type: Easing.OutCubic }
                }
            }
            ColumnLayout {
                id: navigation
                anchors.fill: parent
                anchors.margins: 14
                spacing: 6
                RowLayout {
                    Layout.topMargin: 14
                    Layout.leftMargin: 10
                    Layout.bottomMargin: 26
                    spacing: 10
                    LineIcon { drawing:"M2 4h20v13H2zM12 17v4M7 21h10M6 8h4M14 8h4M6 12h12"; ink:app.accent; Layout.preferredWidth:26; Layout.preferredHeight:26 }
                    Text { text:"桌面增强"; color:app.primary; font.pixelSize:19; font.weight:Font.DemiBold }
                }
                Repeater {
                    id: navItems
                    model: app.pages
                    delegate: Button {
                        id: nav
                        required property int index
                        required property var modelData
                        readonly property bool selected: app.page === index
                        Layout.fillWidth: true
                        Layout.preferredHeight: 44
                        text: modelData.title
                        onClicked: app.page = index
                        background: Rectangle {
                            radius: 14
                            color: nav.hovered && !nav.selected ? "#15e4f4ff" : "transparent"
                            border.color: nav.visualFocus ? app.selected : "transparent"
                        }
                        contentItem: RowLayout {
                            spacing: 10
                            LineIcon { Layout.leftMargin:8; drawing:nav.modelData.icon; ink:nav.selected ? app.primary : app.secondary; Layout.preferredWidth:20; Layout.preferredHeight:20 }
                            Text { text:nav.text; color: nav.selected ? app.primary : app.secondary; font.weight:nav.selected ? Font.DemiBold : Font.Normal; font.pixelSize:15; Layout.fillWidth:true }
                        }
                    }
                }
                Item { Layout.fillHeight: true }
                Text { text:"KDE Plasma  ·  1.0"; color:app.secondary; font.pixelSize:12; Layout.margins:10 }
            }
        }
        ColumnLayout {
            Layout.fillHeight: true
            Layout.fillWidth: true
            Layout.margins: 26
            spacing: 8
            Text { text:app.pages[app.page].title; color:app.primary; font.pixelSize:24; font.weight:Font.DemiBold }
            Text { text:app.pages[app.page].sub; color:app.secondary; font.pixelSize:14; Layout.bottomMargin:12 }
            Flickable {
                id: scroll
                Layout.fillWidth:true
                Layout.fillHeight:true
                contentWidth: width
                contentHeight: options.implicitHeight
                boundsBehavior: Flickable.StopAtBounds
                clip:true
                ScrollBar.vertical: ScrollBar {}
                Connections { target:app; function onPageChanged() { scroll.contentY=0 } }
                ColumnLayout {
                    id: options
                    width: scroll.width - 10
                    enabled: !!app.draft && !app.busy
                    spacing: 8
                    InsetGlass {
                        visible: app.page === 0
                        color: "#155fe5ce"
                        Layout.fillWidth: true
                        Layout.preferredHeight: 126
                        RowLayout {
                            anchors.fill:parent
                            anchors.margins:16
                            spacing:18
                            Rectangle {
                                Layout.preferredWidth:142
                                Layout.fillHeight:true
                                radius:10
                                gradient: Gradient {
                                    GradientStop {position:0;color:"#437168"}
                                    GradientStop {position:1;color:"#223b41"}
                                }
                                RowLayout {
                                    anchors.fill: parent
                                    spacing: app.draft?.options.gap ?? 6
                                    anchors.margins: spacing
                                    Repeater {
                                        model: 2
                                        Rectangle {
                                            required property int index
                                            Layout.fillHeight:true
                                            Layout.fillWidth:true
                                            radius: (app.draft?.radius ?? 12) * 0.57
                                            color: index === 0 ? "#b6e8d7" : "#8babae"
                                            Rectangle { x:10; y:10; width:parent.width*0.45; height:4; radius:2; color:"#527274" }
                                        }
                                    }
                                }
                            }
                            ColumnLayout {
                                Layout.fillWidth:true
                                Repeater {
                                    model: [["gap","留白",4,8],["radius","圆角",0,32]]
                                    delegate: RowLayout {
                                        required property var modelData
                                        Text { text:modelData[1]; font.pixelSize:14; color:app.primary }
                                        Slider {
                                            id: slider
                                            Layout.fillWidth:true
                                            from:modelData[2]; to:modelData[3]; stepSize:1
                                            snapMode:Slider.SnapAlways
                                            handle: Rectangle {
                                                x: slider.leftPadding + slider.visualPosition * (slider.availableWidth - width)
                                                y: (slider.height - height) / 2
                                                implicitWidth: 17; implicitHeight: 17; radius: 9
                                                color: slider.pressed ? "white" : app.selected
                                                border.color: slider.visualFocus ? "white" : Qt.tint(app.selected, "#42ffffff")
                                            }
                                            background: Rectangle {
                                                x:slider.leftPadding; y:(slider.height-height)/2
                                                implicitWidth:100; implicitHeight:5; height:5
                                                width:slider.availableWidth; radius:3; color:"#52616e"
                                                Rectangle { width:slider.visualPosition*parent.width; height:parent.height; radius:3; color:app.selected }
                                            }
                                            Accessible.name:modelData[1]
                                            value: (modelData[0]==="gap" ? app.draft?.options.gap : app.draft?.radius) ?? from
                                            onMoved: app.edit(modelData[0], Math.round(value))
                                        }
                                        Text { Layout.preferredWidth:45; text:Math.round(slider.value)+" px"; color:app.accent; font.pixelSize:14 }
                                    }
                                }
                            }
                        }
                    }
                    Repeater {
                        model: app.pages[app.page].rows
                        delegate: InsetGlass {
                            id: row
                            required property var modelData
                            readonly property string key: modelData[0]
                            Layout.fillWidth:true
                            Layout.preferredHeight: Math.max(74, labels.implicitHeight+22)
                            color: option.hovered || option.visualFocus ? "#1ce1f2ff" : "#10e6f3ff"
                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: 18; anchors.rightMargin: 14
                                ColumnLayout {
                                    id: labels
                                    Layout.fillWidth:true
                                    spacing:5
                                    Text { text:row.modelData[1]; color:app.primary; font.pixelSize:15; font.weight:Font.Medium }
                                    Text { text:row.modelData[2]; Layout.fillWidth:true; wrapMode:Text.WordWrap; color:app.secondary; font.pixelSize:13 }
                                }
                                Switch {
                                    id: option
                                    objectName: row.key
                                    Accessible.name: row.modelData[1]
                                    checked: !!(app.draft?.options[row.key] ?? app.draft?.[row.key])
                                    onToggled: app.edit(row.key,checked)
                                    indicator: Rectangle {
                                        x:option.leftPadding; y:(option.height-height)/2
                                        implicitWidth:42; implicitHeight:24; radius:12
                                        color:option.checked ? app.selected : "#56616d"
                                        border.color:option.visualFocus ? "white" : "transparent"
                                        Rectangle {
                                            x:3+option.visualPosition*18; y:3
                                            width:18;height:18;radius:9
                                            color:option.checked ? (surface.wallpaperAccent.a > 0 ? surface.selectionInk : "#17372e") : "white"
                                        }
                                    }
                                }
                            }
                        }
                    }
                    Text {
                        visible:app.page === 3
                        Layout.fillWidth:true
                        Layout.margins:12
                        wrapMode:Text.WordWrap
                        text:"节能时暂停拖动微倾、跨屏接力、焦点提亮和壁纸景深。所有节能条件解除后，按「窗口动画」里的选择恢复。"
                        color:app.secondary; font.pixelSize:14; lineHeight:1.4
                    }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 10
                Text {
                    Layout.fillWidth:true
                    text: app.errorText || (app.busy ? "正在同步…" : app.dirty ? "有未应用的更改" : "设置已同步")
                    color: app.errorText ? "#ffb2a8" : app.secondary
                    font.pixelSize:13
                    elide:Text.ElideRight
                    ToolTip.text: text
                    ToolTip.visible: hovered.hovered && truncated
                    HoverHandler { id:hovered }
                }
                ActionButton {
                    text:app.errorText ? "重新读取" : "撤销更改"
                    enabled: !app.busy && (!!app.errorText || app.dirty)
                    onClicked: if (app.errorText) app.request(false); else app.draft=app.saved
                }
                ActionButton { text:"应用"; primaryAction:true; enabled: !app.busy && app.dirty; onClicked:app.request(true) }
            }
        }
    }
}
