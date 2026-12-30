import QtCore
import org.kde.kwin

Settings {
    location: StandardPaths.writableLocation(StandardPaths.GenericStateLocation)
              + "/desktop-enhancer/jetbrains-desktops.ini"

    /**
     * 从 IDE 主窗口提取项目身份，切换编辑文件时保持相同的键。
     * @param win KWin 窗口
     * @return 产品和项目组成的键，非项目窗口返回空串
     */
    function projectKey(win) {
        // 1. 仅匹配 JetBrains IDE，忽略工具箱、对话框和附属窗口。
        if (!win || !win.normalWindow || win.deleted || win.transient || win.skipTaskbar) return ""
        const match = /^jetbrains-([a-z]+)(?:-ce|-community)?$/i.exec(win.resourceClass)
        if (!match) return ""
        const product = match[1].toLowerCase()
        if (!["idea", "pycharm", "goland", "webstorm", "datagrip", "rustrover", "clion",
              "rider", "phpstorm", "rubymine", "dataspell", "aqua", "writerside"].includes(product)) return ""

        // 2. 去掉文件名和 KWin 追加的重名序号，保留 IDE 为同名项目显示的路径。
        const project = win.captionNormal.split(" – ", 1)[0].trim()
        if (!project || /^(Welcome to |欢迎使用|Loading[.… ]|正在加载)/i.test(project)) return ""
        const productName = product === "idea" ? "intellij idea" : product
        const title = project.toLowerCase()
        if (title === productName || title.startsWith(productName + " ")) return ""
        return product + "/" + encodeURIComponent(project)
    }

    /**
     * 仅在新窗口首次识别项目时恢复桌面，手动移动和脚本重载时记录实际归属。
     * @param win 项目主窗口
     * @param key 项目标识
     * @param restore 是否允许使用历史记录移动窗口
     */
    function updateDesktop(win, key, restore) {
        // 1. 跳过跨屏过渡、固定到所有桌面和无法区分的同名窗口。
        if (!key || !win || win.deleted || win.onAllDesktops || win.desktops.length !== 1) return
        if (Workspace.stackingOrder.some(other => other !== win && projectKey(other) === key)) return

        // 2. 以桌面 ID 匹配，调整桌面顺序后仍能恢复，删除的桌面则重新学习。
        const saved = value(key, "")
        if (saved === win.desktops[0].id) return
        if (restore && saved) {
            const target = Workspace.desktops.find(desktop => desktop.id === saved)
            if (target) {
                win.desktops = [target]
                return
            }
        }

        // 3. 在窗口存活时交给 KWin 的设置对象保存，强退 IDE 也无需等待关闭信号。
        setValue(key, win.desktops[0].id)
    }
}
