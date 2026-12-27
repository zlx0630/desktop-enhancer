"""从本机已有的 Layan 资源生成跟随系统配色的主题副本，不改原主题或当前桌面。"""
import json
import os
from pathlib import Path
import shutil
import sys
from xml.dom import minidom


def copy_theme(source, target, title, *, ignore=()):
    """保留原作者和许可，为副本设置独立标识。目标已存在时拒绝覆盖。"""
    # 1. 复制资源，保留本机已有的圆角、按钮和无投影设置。
    shutil.copytree(source, target, ignore=shutil.ignore_patterns(*ignore))
    metadata = target / "metadata.json"
    data = json.loads(metadata.read_text())
    plugin = data["KPlugin"]
    plugin["Id"] = target.name
    plugin["Name"] = title
    plugin["Name[zh_CN]"] = "Layan · 壁纸同色"
    metadata.write_text(json.dumps(data, indent=4, ensure_ascii=False) + "\n")

    # 2. 旧式主题选择器也必须能区分原版和副本。
    desktop = target / "metadata.desktop"
    lines = desktop.read_text().splitlines()
    lines[lines.index("X-KDE-PluginInfo-Name=" + source.name)] = "X-KDE-PluginInfo-Name=" + target.name
    desktop.write_text("\n".join("Name=" + title if line.startswith("Name=") else line for line in lines) + "\n")


def prepare(share, stage):
    """在新目录中准备主题，源文件或活动标题栏结构不匹配时中止。"""
    # 1. 仅绑定活动窗口的中心、上边及左上角，右上角由主题镜像。失焦窗口和阴影保持原样。
    original = share / "aurorae/themes/LayanCleanCornersSolidTitle"
    window = stage / "aurorae/themes/LayanWallpaper"
    svg = minidom.parse(str(original / "decoration.svg"))
    nodes = {node.getAttribute("id"): node for node in svg.getElementsByTagName("*")}
    for name in ("decoration-center", "path111-0", "path63-5"):
        node = nodes[name]
        if node.getAttribute("style") != "opacity:1;fill:#31313a":
            raise ValueError(f"标题栏样式不匹配，已停止生成 {name}")
        node.setAttribute("class", "ColorScheme-HeaderBackground")
        node.setAttribute("style", "opacity:1;fill:currentColor")
    style = svg.createElement("style")
    style.setAttribute("type", "text/css")
    style.setAttribute("id", "current-color-scheme")
    style.appendChild(svg.createTextNode(".ColorScheme-HeaderBackground { color: #31313a; }"))
    svg.getElementsByTagName("defs")[0].appendChild(style)

    # 2. KWin 的 KSvg 优先读取 Plasma 主题自带的颜色表。副本省去该文件，改用 KDE 的实时配色。
    stage.mkdir()
    copy_theme(share / "plasma/desktoptheme/Layan-Island", stage / "plasma/desktoptheme/Layan-Island-Accent",
               "Layan Island Wallpaper", ignore=("colors",))
    copy_theme(original, window, "Layan Wallpaper")
    (window / (original.name + "rc")).rename(window / (window.name + "rc"))
    (window / "decoration.svg").write_bytes(svg.toxml(encoding="UTF-8"))


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit("需要指定一个尚不存在的输出目录")
    prepare(Path(os.environ.get("XDG_DATA_HOME", Path.home() / ".local/share")), Path(sys.argv[1]))
