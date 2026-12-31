import QtQuick
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.kwin as KWin
import org.kde.plasma.core as PlasmaCore
import "../material" as Material

KWin.TabBoxSwitcher {
    id: switcher

    // KWin 负责筛选和排序。每次打开再创建界面，关闭后释放预览。
    Instantiator {
        active: switcher.visible

        delegate: PlasmaCore.Dialog {
            id: dialog
            // 入场时祖先布局也在缩放。按当前比例换算一像素余量，逐帧更新合成器的保护范围。
            function protectedArea(item: Item, x: real, y: real, width: real, height: real): rect {
                const margin = 1 / contentGrid.scale
                return item.mapToItem(dialog.contentItem, x - margin, y - margin, width + 2 * margin, height + 2 * margin)
            }
            // 实时缩略图不参加字色变换。按预览容器计算可见范围，兼容竖排、缩放和从右到左的布局。
            readonly property rect enhancerPreview: previewBox.visible && previewBox.width && previewBox.height
                ? protectedArea(previewBox, 0, 0, previewBox.width, previewBox.height)
                : Qt.rect(0, 0, 0, 0)

            // 图标列两侧给缩放动画留出间距，正文仍独立适配。
            readonly property rect enhancerIcons: protectedArea(windowList,
                panel.LayoutMirroring.enabled ? windowList.width - 58 : 0, 0, 58, windowList.height)
            // 选中行已按壁纸色确定字色，滚动和切换时保持底色与文字同步。
            readonly property rect enhancerSelection: selection.visible && selection.wallpaperAccent.a > 0
                ? protectedArea(windowList, selection.x, selection.y - windowList.contentY, selection.width, selection.height)
                : Qt.rect(0, 0, 0, 0)
            location: PlasmaCore.Types.Floating
            backgroundHints: PlasmaCore.Types.NoBackground
            flags: Qt.ToolTip | Qt.X11BypassWindowManagerHint
            visible: true
            x: Math.round(switcher.screenGeometry.x + (switcher.screenGeometry.width - width) / 2)
            y: Math.round(switcher.screenGeometry.y + (switcher.screenGeometry.height - height) / 2)

            mainItem: FocusScope {
                id: panel

                readonly property bool sideBySide: width >= 680
                readonly property bool showPreview: sideBySide || height >= 340
                // 列表约占三分之一，窄屏保留标题和图标的最小阅读宽度
                readonly property int sidebar: Math.max(255, Math.round(width * 0.32))
                // 窗口行最小高度，单位为逻辑像素。大号系统字体由行内文字继续撑开
                readonly property int rowHeight: 60
                // 相邻两行起点间的距离，统一计算列表留位和可见的完整行数
                readonly property int rowStep: rowHeight + windowList.spacing
                // 预览按 3:2 留位，宽度扣除外边距、列间距和预览留白，高度仅扣除两层留白
                readonly property int listHeight: Math.min(840, Math.max(
                    Math.round((width - sidebar - 76) * 2 / 3) + 60,
                    32 + windowList.count * rowStep))
                // 上下排列时按整行分配高度，窗口较少时把多余空间留给预览
                readonly property int stackedListHeight: Math.max(1, Math.min(windowList.count,
                    Math.round(height * 0.43 / rowStep))) * rowStep - windowList.spacing
                // 选中反馈时长跟随系统动画速度，单位为毫秒。关闭动画时直接显示最终状态
                readonly property int motionDuration: Kirigami.Units.shortDuration
                // 连切时高光和图标用半程时间跟上选中行，右侧直接显示新窗口
                readonly property int stepDuration: windowList.rapid ? Math.round(motionDuration / 2) : motionDuration
                // 只在面板创建时过渡一次。模糊遮罩保持固定，松开修饰键立即销毁面板
                property real arrival: 1

                function findClient(wId) {
                    if (wId === undefined || wId === null) return null
                    const list = KWin.Workspace?.stackingOrder
                    if (!list) return null
                    const target = String(wId)
                    for (let i = 0; i < list.length; ++i) {
                        const w = list[i]
                        if (w && String(w.internalId) === target) return w
                    }
                    return null
                }

                function desktopBadgeFor(wId) {
                    const desktops = KWin.Workspace?.desktops
                    if (!desktops || desktops.length <= 1) return ""
                    const client = findClient(wId)
                    if (!client) return ""
                    if (client.onAllDesktops) return qsTr("全桌面")
                    const assigned = client.desktops
                    if (!assigned || assigned.length === 0) return ""
                    const idx = desktops.indexOf(assigned[0])
                    return idx >= 0 ? qsTr("桌面 %1").arg(idx + 1) : ""
                }

                function isOtherDesktop(wId) {
                    const desktops = KWin.Workspace?.desktops
                    if (!desktops || desktops.length <= 1) return false
                    const client = findClient(wId)
                    if (!client || client.onAllDesktops) return false
                    const assigned = client.desktops
                    if (!assigned || assigned.length === 0) return false
                    return assigned[0] !== KWin.Workspace.currentVirtualDesktop
                }

                function closeEntry(idx, wId) {
                    if (idx >= 0 && typeof switcher.model?.close === "function") {
                        switcher.model.close(idx)
                        return
                    }
                    const client = findClient(wId)
                    if (client && typeof client.closeWindow === "function") client.closeWindow()
                }

                function toggleMinimizeEntry(wId) {
                    const client = findClient(wId)
                    if (client) client.minimized = !client.minimized
                }

                NumberAnimation on arrival {
                    from: 0
                    to: 1
                    running: panel.motionDuration > 0
                    duration: Math.round(panel.motionDuration * 1.8)
                    easing.type: Easing.OutQuint
                }
                Kirigami.Theme.colorSet: Kirigami.Theme.Window

                focus: true
                width: Math.max(1, Math.min(1600, switcher.screenGeometry.width - 40,
                    Math.max(1180, Math.round(switcher.screenGeometry.width * 0.86))))
                height: Math.max(1, Math.min(sideBySide ? listHeight : 800, switcher.screenGeometry.height - 40))

                LayoutMirroring.enabled: Qt.application.layoutDirection === Qt.RightToLeft
                LayoutMirroring.childrenInherit: true

                Material.LiquidGlass {
                    id: surface
                    objectName: "switcherGlass"
                    anchors.fill: parent
                    radius: 30
                    glint: 0.75
                    opacity: 0.84 + 0.16 * panel.arrival
                    blurWindow: true
                }

                GridLayout {
                    id: contentGrid
                    anchors.fill: parent
                    anchors.margins: panel.height >= 360 ? 16 : 10
                    scale: 0.974 + 0.026 * panel.arrival
                    opacity: 0.68 + 0.32 * panel.arrival
                    columns: panel.sideBySide ? 2 : 1
                    columnSpacing: 16
                    rowSpacing: 12

                    Item {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        Layout.preferredWidth: panel.sideBySide ? panel.sidebar : panel.width
                        Layout.maximumWidth: panel.sideBySide ? panel.sidebar : Infinity
                        // 竖向排列时为列表分配实际高度，避免被下方预览挤到只剩一行。
                        Layout.minimumHeight: !panel.sideBySide && panel.showPreview ? panel.stackedListHeight : 0
                        Layout.maximumHeight: !panel.sideBySide && panel.showPreview ? panel.stackedListHeight : Infinity

                        ListView {
                            id: windowList
                            objectName: "windows"

                            anchors.verticalCenter: parent.verticalCenter
                            width: parent.width
                            // 屏幕高度不足时整行滚动，避免底部只露出半个图标或半行标题
                            readonly property int visibleRows: Math.max(1, Math.min(count,
                                Math.floor((parent.height + spacing) / panel.rowStep)))
                            height: Math.min(parent.height, visibleRows * panel.rowStep - spacing)
                            clip: true
                            boundsBehavior: Flickable.StopAtBounds
                            snapMode: ListView.SnapToItem
                            keyNavigationEnabled: false
                            currentIndex: switcher.currentIndex
                            model: switcher.model
                            reuseItems: true
                            spacing: 4
                            highlightMoveDuration: 0
                            // 每次切换只判断上一次过渡是否来得及结束，长按期间持续跳过旧图。
                            property bool rapid: false
                            Timer {
                                id: stepWindow
                                interval: panel.motionDuration
                            }
                            onCurrentItemChanged: {
                                // 首次创建和空列表没有可供淡出的窗口。
                                rapid = stepWindow.running
                                if (currentItem && panel.motionDuration > 0) stepWindow.restart()
                            }

                            // 所有行共用一块活动玻璃。挂在滚动内容下，保留列表原生的选中和滚动逻辑。
                            Material.LiquidGlass {
                                id: selection
                                objectName: "selectionGlass"
                                parent: windowList.contentItem
                                z: -1
                                enabled: false
                                visible: !!windowList.currentItem
                                // 当前行在滚动内容里的纵坐标，首尾循环和大跨度跳转直接到位
                                readonly property real destination: windowList.currentItem?.y ?? 0
                                // 前缘先到，后缘沿同一方向跟上。只拉伸选中底色，标题、点击区域和预览保持原位。
                                property real leading: destination
                                property real trailing: destination
                                readonly property real stretch: Math.min(14, Math.abs(leading - trailing))
                                y: leading - (leading > trailing ? stretch : 0)
                                x: stretch * 0.18
                                width: windowList.width - 2 * x
                                height: (windowList.currentItem?.height ?? panel.rowHeight) + stretch
                                radius: 18 + stretch * 0.5
                                // 和候选窗共用本屏主色，只有选中行隔绝下层应用的颜色。
                                glint: 0.42
                                color: selectionColor(1, Qt.alpha("#b7b7b7", 0.24))
                                Behavior on leading {
                                    enabled: panel.motionDuration > 0 && Math.abs(selection.destination - selection.leading) <= panel.rowStep * 1.5
                                    NumberAnimation { duration: panel.stepDuration; easing.type: Easing.OutQuint }
                                }
                                Behavior on trailing {
                                    enabled: panel.motionDuration > 0 && Math.abs(selection.destination - selection.trailing) <= panel.rowStep * 1.5
                                    NumberAnimation { duration: Math.round(panel.stepDuration * 1.35); easing.type: Easing.OutCubic }
                                }
                            }

                            delegate: MouseArea {
                                id: row

                                required property int index
                                required property string caption
                                required property var icon
                                required property var windowId
                                required property bool minimized

                                readonly property bool selected: ListView.isCurrentItem

                                width: windowList.width
                                height: Math.max(panel.rowHeight, captionText.implicitHeight + 18)
                                hoverEnabled: true
                                acceptedButtons: Qt.LeftButton | Qt.MiddleButton

                                Accessible.role: Accessible.ListItem
                                Accessible.name: caption
                                Accessible.selected: selected

                                onClicked: mouse => {
                                    if (mouse.button === Qt.MiddleButton) panel.closeEntry(index, windowId)
                                    else switcher.model.activate(index)
                                }

                                Rectangle {
                                    anchors.fill: parent
                                    radius: 18
                                    color: "#16ffffff"
                                    visible: row.containsMouse && !row.selected
                                }

                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: 16
                                    anchors.rightMargin: 16
                                    spacing: 14

                                    Kirigami.Icon {
                                        Layout.preferredWidth: 36
                                        Layout.preferredHeight: 36
                                        source: row.icon
                                        opacity: row.minimized && !row.selected ? 0.6 : 1
                                        scale: row.selected ? 1.09 : 1
                                        Behavior on scale {
                                            NumberAnimation { duration: panel.stepDuration; easing.type: Easing.OutCubic }
                                        }
                                    }

                                    Material.GlassText {
                                        id: captionText

                                        Layout.fillWidth: true
                                        text: row.caption
                                        textFormat: Text.PlainText
                                        color: row.selected ? selection.selectionInk : row.minimized ? "#c8cfdb" : "#f0f4fa"
                                        font.pixelSize: Math.max(17, Math.round(Kirigami.Theme.defaultFont.pixelSize * 1.2))
                                        style: Text.Raised
                                        styleColor: "#8a071527"
                                        elide: Text.ElideMiddle
                                    }

                                    Rectangle {
                                        readonly property string badgeText: panel.isOtherDesktop(row.windowId) ? panel.desktopBadgeFor(row.windowId) : ""
                                        visible: badgeText.length > 0
                                        Layout.alignment: Qt.AlignVCenter
                                        implicitWidth: deskLabel.implicitWidth + 12
                                        implicitHeight: 20
                                        radius: 10
                                        color: row.selected ? Qt.alpha(selection.selectionInk, 0.14) : "#22ffffff"
                                        border.width: 1
                                        border.color: row.selected ? Qt.alpha(selection.selectionInk, 0.24) : "#28ffffff"
                                        Material.GlassText {
                                            id: deskLabel
                                            anchors.centerIn: parent
                                            text: parent.badgeText
                                            font.pixelSize: 11
                                            color: row.selected ? selection.selectionInk : "#d4dce8"
                                        }
                                    }

                                    Rectangle {
                                        visible: row.minimized
                                        Layout.alignment: Qt.AlignVCenter
                                        implicitWidth: minLabel.implicitWidth + 12
                                        implicitHeight: 20
                                        radius: 10
                                        color: row.selected ? Qt.alpha(selection.selectionInk, 0.14) : "#22ffffff"
                                        border.width: 1
                                        border.color: row.selected ? Qt.alpha(selection.selectionInk, 0.24) : "#28ffffff"
                                        Material.GlassText {
                                            id: minLabel
                                            anchors.centerIn: parent
                                            text: qsTr("已最小化")
                                            font.pixelSize: 11
                                            color: row.selected ? selection.selectionInk : "#d4dce8"
                                        }
                                    }

                                    MouseArea {
                                        id: closeBtn
                                        visible: row.containsMouse || row.selected
                                        Layout.preferredWidth: 22
                                        Layout.preferredHeight: 22
                                        Layout.alignment: Qt.AlignVCenter
                                        hoverEnabled: true
                                        cursorShape: Qt.PointingHandCursor
                                        onClicked: mouse => {
                                            mouse.accepted = true
                                            panel.closeEntry(row.index, row.windowId)
                                        }
                                        Rectangle {
                                            anchors.fill: parent
                                            radius: 11
                                            color: closeBtn.containsMouse
                                                ? (row.selected ? Qt.alpha(selection.selectionInk, 0.26) : "#48ffffff")
                                                : (row.selected ? Qt.alpha(selection.selectionInk, 0.10) : "#1effffff")
                                            Material.GlassText {
                                                anchors.centerIn: parent
                                                anchors.verticalCenterOffset: -0.5
                                                text: "×"
                                                font.pixelSize: 14
                                                color: row.selected ? selection.selectionInk : "#dce6f2"
                                            }
                                        }
                                    }
                                }
                            }
                        }

                        Material.GlassText {
                            anchors.centerIn: parent
                            width: parent.width - 24
                            horizontalAlignment: Text.AlignHCenter
                            color: "#b1b3b9"
                            wrapMode: Text.Wrap
                            text: i18ndc("kwin", "@info:placeholder no entries in the task switcher", "No open windows")
                            visible: windowList.count === 0
                        }
                    }

                    // 预览和列表共享外层玻璃，缩略图四周不再单独铺底。
                    Item {
                        id: previewBox
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        Layout.preferredWidth: panel.sideBySide ? panel.width - panel.sidebar - 48 : panel.width
                        Layout.preferredHeight: panel.height
                        visible: panel.showPreview && !!windowList.currentItem

                        // 先将新窗口按原尺寸完整铺在下层，淡出旧图时两图重叠区不会透出玻璃。
                        Loader {
                            id: preview
                            objectName: "selectedPreview"

                            anchors.fill: parent
                            anchors.margins: 14
                            // 跟随窗口标识而不是行号，列表复用委托时也能及时换图。
                            readonly property var targetId: panel.showPreview && switcher.compositing
                                ? windowList.currentItem?.windowId : null
                            // 切换前先让旧图接管该标识，再更新当前缩略图。
                            property var displayedId: null
                            active: !!displayedId
                            sourceComponent: KWin.WindowThumbnail {
                                wId: preview.displayedId
                            }
                            onTargetIdChanged: {
                                // 1. 连切、反向或关闭预览时取消上次过渡，立即释放更早的窗口。
                                const animate = targetId && displayedId && panel.arrival === 1
                                    && panel.motionDuration > 0 && !windowList.rapid && !dissolve.running
                                dissolve.stop()
                                // 2. 在当前缩略图换源前接续旧画面，首帧和关闭动画时直接显示选中项。
                                if (animate) {
                                    outgoing.windowId = displayedId
                                    dissolve.start()
                                }
                                displayedId = targetId
                            }
                        }

                        // 仅在淡化期间保留第二张预览。动画结束或中断时 Loader 自动回收缩略图。
                        Loader {
                            id: outgoing
                            anchors.fill: preview
                            active: dissolve.running
                            // 此次淡化开始时的原窗口标识，不跟随当前选中行变化。
                            property var windowId
                            sourceComponent: KWin.WindowThumbnail {
                                wId: outgoing.windowId
                            }
                            NumberAnimation on opacity {
                                id: dissolve
                                running: false
                                from: 1
                                to: 0
                                duration: panel.motionDuration
                                easing.type: Easing.OutCubic
                            }
                        }

                        Rectangle {
                            anchors.fill: preview
                            anchors.margins: -1
                            radius: 12
                            color: "transparent"
                            border.width: 1
                            border.color: Qt.alpha("white", 0.22)
                            visible: preview.active
                            enabled: false
                        }

                        Rectangle {
                            readonly property string badge: panel.desktopBadgeFor(windowList.currentItem?.windowId)
                            visible: preview.active && badge.length > 0
                            anchors.top: preview.top
                            anchors.right: preview.right
                            anchors.margins: 10
                            implicitWidth: previewDeskLabel.implicitWidth + 16
                            implicitHeight: 24
                            radius: 12
                            color: "#c2141a22"
                            border.width: 1
                            border.color: "#3cffffff"
                            enabled: false
                            Material.GlassText {
                                id: previewDeskLabel
                                anchors.centerIn: parent
                                text: parent.badge
                                font.pixelSize: 11
                                font.weight: Font.Medium
                                color: "#edf3fb"
                            }
                        }

                        Rectangle {
                            visible: preview.active
                            anchors.right: preview.right
                            anchors.bottom: preview.bottom
                            anchors.margins: 10
                            implicitWidth: hintLabel.implicitWidth + 16
                            implicitHeight: 22
                            radius: 11
                            color: "#b012171e"
                            border.width: 1
                            border.color: "#28ffffff"
                            enabled: false
                            Material.GlassText {
                                id: hintLabel
                                anchors.centerIn: parent
                                text: qsTr("W 关闭 · M 最小化 · 中键关闭")
                                font.pixelSize: 11
                                color: "#9fb0c6"
                            }
                        }

                        Kirigami.Icon {
                            anchors.centerIn: parent
                            width: 44
                            height: 44
                            source: windowList.currentItem?.icon ?? ""
                            visible: !preview.active
                        }
                    }
                }

                Keys.onPressed: event => {
                    const backward = event.key === Qt.Key_Up || event.key === Qt.Key_Left;
                    const forward = event.key === Qt.Key_Down || event.key === Qt.Key_Right;
                    if ((backward || forward) && windowList.count > 0) {
                        const offset = backward ? -1 : 1;
                        switcher.currentIndex = (switcher.currentIndex + offset + windowList.count) % windowList.count;
                        event.accepted = true;
                    } else if ((event.key === Qt.Key_W || event.key === Qt.Key_Delete) && windowList.count > 0) {
                        panel.closeEntry(switcher.currentIndex, windowList.currentItem?.windowId);
                        event.accepted = true;
                    } else if (event.key === Qt.Key_M && windowList.count > 0) {
                        panel.toggleMinimizeEntry(windowList.currentItem?.windowId);
                        event.accepted = true;
                    }
                }
            }

            onSceneGraphError: () => {}
        }
    }
}
