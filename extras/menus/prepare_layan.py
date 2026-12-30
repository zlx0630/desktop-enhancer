"""从本机已有的 Layan 资源生成跟随系统配色的主题副本，不改原主题或当前桌面。"""
import gzip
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


def tint_list_highlights(path):
    """让 Plasma 列表的悬停、选中和按下背景读取系统选中色，保留原有边距和圆角。"""
    # 1. 每种状态由中心、四边和四角拼成。整组使用同一透明度，避免分片接缝。
    svg = minidom.parseString(gzip.decompress(path.read_bytes()))
    groups = {node.getAttribute("id"): node for node in svg.getElementsByTagName("g")}
    parts = ("center", "left", "right", "top", "bottom", "topleft", "topright", "bottomleft", "bottomright")
    for state, opacity in (("hover", "0.42"), ("selected", "0.60"), ("selected+hover", "0.74")):
        for part in parts:
            name = f"{state}-{part}"
            group = groups.get(name)
            shapes = group.getElementsByTagName("*") if group is not None else []
            if (len(shapes) != 1 or shapes[0].getAttribute("class") != "ColorScheme-Text"
                    or shapes[0].getAttribute("fill") != "currentColor"):
                raise ValueError(f"列表高亮样式不匹配，已停止生成 {name}")
            shapes[0].setAttribute("class", "ColorScheme-Highlight")
            group.setAttribute("style", f"opacity:{opacity}")

    # 2. 所有分片校验通过后再写回副本，普通行与其余主题元素保持不变。
    path.write_bytes(gzip.compress(svg.toxml(encoding="UTF-8"), mtime=0))


def prepare(share, stage):
    """在新目录中准备主题，源文件或标题栏结构不匹配时中止。"""
    # 1. 两种窗口状态都只改中心、上沿和左上角，右上角由主题镜像。阴影保持原样。
    original = share / "aurorae/themes/LayanCleanCornersSolidTitle"
    window = stage / "aurorae/themes/LayanWallpaper"
    svg = minidom.parse(str(original / "decoration.svg"))
    nodes = {node.getAttribute("id"): node for node in svg.getElementsByTagName("*")}
    inactive = ("decoration-inactive-center", "path992", "path958")
    for name in ("decoration-center", "path111-0", "path63-5", *inactive):
        node = nodes[name]
        if node.getAttribute("style") != "opacity:1;fill:#31313a":
            raise ValueError(f"标题栏样式不匹配，已停止生成 {name}")
        # 2. Aurorae 以元素名切换状态，KSvg 只提供一种标题底色。失焦时在不透明原底上叠四分之一活动色。
        if name in inactive:
            layer = svg.createElement("g")
            layer.setAttribute("id", name)
            node.parentNode.replaceChild(layer, node)
            node.removeAttribute("id")
            layer.appendChild(node)
            node = layer.appendChild(node.cloneNode(deep=True))
        node.setAttribute("class", "ColorScheme-HeaderBackground")
        opacity = "0.25" if name in inactive else "1"
        node.setAttribute("style", f"opacity:{opacity};fill:currentColor")
    style = svg.createElement("style")
    style.setAttribute("type", "text/css")
    style.setAttribute("id", "current-color-scheme")
    style.appendChild(svg.createTextNode(".ColorScheme-HeaderBackground { color: #31313a; }"))
    svg.getElementsByTagName("defs")[0].appendChild(style)

    # 3. KWin 的 KSvg 优先读取 Plasma 主题自带的颜色表。副本省去该文件，改用 KDE 的实时配色。
    stage.mkdir()
    plasma = stage / "plasma/desktoptheme/Layan-Island-Accent"
    copy_theme(share / "plasma/desktoptheme/Layan-Island", plasma, "Layan Island Wallpaper", ignore=("colors",))
    tint_list_highlights(plasma / "widgets/viewitem.svgz")
    copy_theme(original, window, "Layan Wallpaper")
    (window / (original.name + "rc")).rename(window / (window.name + "rc"))
    (window / "decoration.svg").write_bytes(svg.toxml(encoding="UTF-8"))
    # 4. 清理上游按钮 SVG 中悬空的 #g1000 引用，消除 KWin 开窗日志噪音。
    for button in ("maximize.svg", "restore.svg"):
        btn_path = window / button
        if not btn_path.exists():
            continue
        btn_svg = minidom.parse(str(btn_path))
        btn_ids = {n.getAttribute("id") for n in btn_svg.getElementsByTagName("*") if n.hasAttribute("id")}
        removed = False
        for use in list(btn_svg.getElementsByTagName("use")):
            href = use.getAttribute("xlink:href") or use.getAttribute("href")
            if href.startswith("#") and href[1:] not in btn_ids:
                use.parentNode.removeChild(use)
                removed = True
        if removed:
            btn_path.write_bytes(btn_svg.toxml(encoding="UTF-8"))


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit("需要指定一个尚不存在的输出目录")
    prepare(Path(os.environ.get("XDG_DATA_HOME", Path.home() / ".local/share")), Path(sys.argv[1]))
