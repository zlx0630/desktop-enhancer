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
        if (!win || !win.normalWindow || win.deleted || win.transient || win.modal || win.skipTaskbar) return ""
        const match = /^jetbrains-([a-z]+)(?:-ce|-community)?$/i.exec(win.resourceClass)
        if (!match) return ""
        const product = match[1].toLowerCase()
        if (!["idea", "pycharm", "goland", "webstorm", "datagrip", "rustrover", "clion",
              "rider", "phpstorm", "rubymine", "dataspell", "aqua", "writerside"].includes(product)) return ""

        // 2. 去掉文件名和 KWin 追加的重名序号，保留 IDE 为同名项目显示的路径。
        const parts = win.captionNormal.split(/\s+[–—]\s+|\s+-\s+/)
        const hasSeparator = parts.length > 1
        const project = parts[0].trim()
        if (!project || /^(Welcome to |欢迎使用|Loading[.… ]|正在加载|Opening[.… ]|正在打开|Updating[.… ]|正在更新|Migrating[.… ]|正在迁移|Indexing[.… ]|正在索引|设置$|Settings$|Preferences$|Project Structure$|项目结构$|Tip of the Day$|每日提示$|New Project$|新建项目$|Confirm Exit$|确认退出$|About |关于|Find in Files|在文件中查找|Choose |选择|Plugins$|插件$)/i.test(project)) return ""
        if (!hasSeparator) {
            // 忽略拆出的编辑器标签页（如 README.md [hawa]）和独立文件窗；同名项目路径（含 / 或 ~）保留。
            if (/^.+?\.[a-z0-9]{1,10}\s+\[[^\/~\\]+\]$/i.test(project)) return ""
            if (/^[^/\s]+\.(java|kt|kts|scala|groovy|gradle|xml|yml|yaml|json|toml|properties|conf|ini|md|txt|proto|sql|sh|py|rs|go|js|jsx|ts|tsx|vue|html|css|scss|less|c|cc|cpp|h|hpp|qml|cmake|log|csv)$/i.test(project)) return ""
        }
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
     * @return true 表示已完成处理或无需重试；false 表示窗口桌面尚未就绪，应保留恢复资格
     */
    function updateDesktop(win, key, restore) {
        // 1. 窗口桌面未就绪时保留恢复资格，避免稍后用当前桌面覆盖旧记忆。
        if (!key || !win || win.deleted || win.onAllDesktops || win.desktops.length !== 1) return false
        if (Workspace.stackingOrder.some(other => other !== win && projectKey(other) === key)) return true

        // 2. 以桌面 ID 匹配，调整桌面顺序后仍能恢复，删除的桌面则重新学习。
        const saved = value(key, "")
        if (saved === win.desktops[0].id) return true
        if (restore && saved) {
            const target = Workspace.desktops.find(desktop => desktop.id === saved)
            if (target) {
                win.desktops = [target]
                return true
            }
        }

        // 3. 在窗口存活时立即落盘，强退 IDE 或崩溃前也不会丢失最新桌面归属。
        setValue(key, win.desktops[0].id)
        sync()
        return true
    }
}
