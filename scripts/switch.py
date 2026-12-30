#!/usr/bin/env python3
"""在已有双屏桌面安装或回退。保留未涉及的面板、快捷键和其他 KWin 选项。"""
import argparse
import datetime
import json
import os
from pathlib import Path
import shutil
import subprocess
import time

HOME = Path.home()
LOCAL = HOME / ".local"
CONFIG = HOME / ".config"
STATE = LOCAL / "state/desktop-enhancer"
OLD = ("fitwindowmargins", "floatingtiles", "raiseonscreenchange", "followcrossscreenshortcut")
NAME = "desktop-enhancer"
FLAGS = {**{old: "false" for old in OLD}, NAME: "true"}
EFFECTS = ("draginset", "screenpass", "softfocusrise", "wallfocus")
GLASS = "share/desktop-enhancer/glass"
PARTS = (
    GLASS,
    "lib/desktop-enhancer/libdesktop_plasma_runtime.so",
    "bin/desktop-enhancer", "bin/desktop-enhancer-settings", "bin/plasma-window-gaps",
    "share/applications/desktop-enhancer.desktop",
    "share/plasma/plasmoids/org.desktopenhancer.messageisland",
    "share/plasma/plasmoids/org.desktopenhancer.windowtitle",
    "share/kwin/scripts/desktop-enhancer",
)
GAPS = "plasma-window-gaps.service"
SHELL = "plasma-plasmashell.service"


def run(*args):
    """执行固定参数的本机命令，失败时中断当前步骤。"""
    return subprocess.check_output(args, text=True, timeout=25).strip()


def scripting(method, *args):
    """仅向正在运行的 KWin 发送脚本管理请求。"""
    return run("qdbus6", "org.kde.KWin", "/Scripting", "org.kde.kwin.Scripting." + method, *args)


def read_flags():
    """记录每一个旧开关是否存在，回滚时保留未配置状态。"""
    return {key: run("kreadconfig6", "--file", "kwinrc", "--group", "Plugins",
                     "--key", key+"Enabled", "--default", "unset") for key in FLAGS}


def write_flags(flags):
    """只替换五个脚本的启用状态。"""
    for name in FLAGS:
        value = flags[name]
        if value not in ("true", "false", "unset"):
            raise ValueError("Unexpected KWin setting")
        run("kwriteconfig6", "--file", "kwinrc", "--group", "Plugins", "--key", name+"Enabled",
            "--delete" if value == "unset" else value)
    if read_flags() != flags:
        raise RuntimeError("KWin settings did not persist")


def stop_scripts():
    """确认旧窗口监听已经释放后再启动目标版本。"""
    for name in FLAGS:
        if scripting("isScriptLoaded", name) == "true":
            scripting("unloadScript", name)
    for _ in range(20):
        if all(scripting("isScriptLoaded", name) == "false" for name in FLAGS):
            return
        time.sleep(0.1)
    raise RuntimeError("Scripts still running")


def activate(flags):
    """重载留白、窗口脚本及面板，保持 KWin 和应用进程运行。"""
    write_flags(flags)
    run("systemctl", "--user", "restart", GAPS)
    scripting("start")
    time.sleep(1.2)
    for name in FLAGS:
        if (scripting("isScriptLoaded", name) == "true") != (flags[name] == "true"):
            raise RuntimeError(f"Unexpected KWin state for {name}")
    run("systemctl", "--user", "restart", SHELL)
    time.sleep(4)
    run("systemctl", "--user", "is-active", GAPS)
    run("systemctl", "--user", "is-active", SHELL)
    run("qdbus6", "org.kde.plasmashell", "/PlasmaShell", "org.freedesktop.DBus.Peer.Ping")


def copy_part(source, target):
    """只复制一个固定组件，已存在的目录保留原结构。"""
    target.parent.mkdir(parents=True, exist_ok=True)
    if source.is_dir():
        shutil.copytree(source, target)
    else:
        shutil.copy2(source, target)


def replace(source, target):
    """同一文件系统上交换文件或目录，避免截断已映射的动态库。"""
    target.parent.mkdir(parents=True, exist_ok=True)
    if target.exists():
        run("mv", "--exchange", "--no-copy", "-T", source, target)
    else:
        source.rename(target)


def restore(backup):
    """恢复切换前的文件与开关，单独保留被撤下的版本。"""
    if backup.parent != STATE or not (backup/"before.json").is_file():
        raise ValueError("Invalid desktop backup")
    state = json.loads((backup/"before.json").read_text())
    if (backup/"rollback").exists():
        raise RuntimeError("This backup has already been used")
    stop_scripts()
    removed = backup/"rollback"
    removed.mkdir()
    for rel in PARTS:
        # 旧备份没有管理共享材质，回退时不动后来安装的切换器资源。
        if rel == GLASS and not state.get("sharedGlass"):
            continue
        old = backup/"files"/rel
        path = LOCAL/rel
        if old.exists():
            copy_part(old, removed/rel)
            replace(removed/rel, path)
        elif path.exists():
            (removed/rel).parent.mkdir(parents=True, exist_ok=True)
            path.rename(removed/rel)
    config = CONFIG/"desktop-enhancer.json"
    if config.exists():
        config.rename(removed/config.name)
    if (backup/config.name).exists():
        shutil.copy2(backup/config.name, config)
    activate(state["flags"])
    for effect in EFFECTS:
        enabled = effect in state["effects"]
        if (run("qdbus6","org.kde.KWin","/Effects","org.kde.kwin.Effects.isEffectLoaded",effect)=="true") != enabled:
            method = "loadEffect" if enabled else "unloadEffect"
            run("qdbus6","org.kde.KWin","/Effects","org.kde.kwin.Effects."+method,effect)
    print("Previous desktop restored")


def install(stage):
    """先校验本机已有桌面和安装包，创建独立备份后才切换。"""
    # 1. 只接管本机已有的四脚本布局，不替换其他机器上的服务或特效。
    flags = read_flags()
    if flags[NAME] == "true":
        raise RuntimeError("Already installed. Roll back before reinstalling the native module.")
    if not all(flags[name] == "true" for name in OLD):
        raise RuntimeError("Expected the existing four-script desktop")
    run("systemctl", "--user", "is-active", GAPS)
    run("systemctl", "--user", "is-active", SHELL)
    run("diff", "-q", stage/"share/desktop-enhancer"/GAPS, CONFIG/"systemd/user"/GAPS)
    for name in EFFECTS:
        run("diff","-qr", stage/"share/kwin/effects"/name, LOCAL/"share/kwin/effects"/name)
    for rel in PARTS:
        if not (stage/rel).exists() or (LOCAL/rel).is_symlink():
            raise RuntimeError(f"Unexpected package path: {rel}")

    # 2. 固定切换范围。kwinrc 和面板配置仅留存快照，回滚按键恢复。
    backup = STATE/datetime.datetime.now().strftime("%Y%m%d-%H%M%S")
    backup.mkdir(parents=True,mode=0o700)
    print("Backup",backup,flush=True)
    for name in ("kwinrc", "plasma-org.kde.plasma.desktop-appletsrc", "desktop-enhancer.json"):
        if (CONFIG/name).exists():
            copy_part(CONFIG/name,backup/name)
    copy_part(CONFIG/"systemd/user"/GAPS,backup/GAPS)
    for name in OLD:
        copy_part(LOCAL/"share/kwin/scripts"/name,backup/"original-scripts"/name)
    for rel in PARTS:
        path=LOCAL/rel
        if path.exists():
            copy_part(path,backup/"files"/rel)
        copy_part(stage/rel,backup/"incoming"/rel)
    loaded=run("qdbus6","org.kde.KWin","/Effects","org.kde.kwin.Effects.loadedEffects").splitlines()
    (backup/"before.json").write_text(json.dumps({"flags":flags,"effects":sorted(set(loaded)&set(EFFECTS)),"sharedGlass":True}))

    # 3. 切换并核对两个面板共享库。异常时恢复之前的脚本和文件。
    try:
        stop_scripts()
        for rel in PARTS:
            replace(backup/"incoming"/rel,LOCAL/rel)
            run("diff","-qr",stage/rel,LOCAL/rel)
        run(LOCAL/"bin/desktop-enhancer", "--init")
        activate(FLAGS)
        pid=run("systemctl","--user","show",SHELL,"--property=MainPID","--value")
        maps=Path(f"/proc/{pid}/maps").read_text()
        for lib in ("libdesktop_plasma_runtime.so","libwindowtitle.so","libislandcore.so"):
            if lib not in maps:
                raise RuntimeError(f"Missing loaded module: {lib}")
    except Exception:
        restore(backup)
        raise
    shutil.rmtree(backup/"incoming")
    print("Desktop Enhancer active")


if __name__ == "__main__":
    parser=argparse.ArgumentParser()
    mode=parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--install", type=Path)
    mode.add_argument("--rollback", type=Path)
    args=parser.parse_args()
    if os.geteuid()==0 or Path(os.getenv("XDG_CONFIG_HOME",CONFIG))!=CONFIG:
        raise SystemExit("Use the desktop account and its default configuration directory")
    if args.install:
        install(args.install.resolve())
    else:
        restore(args.rollback.resolve())
