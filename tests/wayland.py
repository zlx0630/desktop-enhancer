"""在独立会话总线、配置和两个虚拟屏幕中验证切换。"""
import os
from pathlib import Path
import subprocess as sp
import sys
import tempfile
import time


def isolated(stage):
    """创建临时桌面，仅允许测试总线连接虚拟 KWin。"""
    with tempfile.TemporaryDirectory(prefix="enhancer-check-") as home:
        base = Path(home)
        env = {k: os.environ[k] for k in ("PATH", "LANG") if k in os.environ}
        for key, sub in [("HOME", ""), ("XDG_RUNTIME_DIR", "run"), ("XDG_STATE_HOME", "state"),
                         ("XDG_CONFIG_HOME", "config"), ("XDG_CACHE_HOME", "cache")]:
            (base / sub).mkdir(mode=0o700, exist_ok=True)
            env[key] = str(base / sub)
        env.update(XDG_DATA_HOME=str(stage / "share"), QT_FORCE_STDERR_LOGGING="1",
                   QT_NO_XDG_DESKTOP_PORTAL="1", LIBGL_ALWAYS_SOFTWARE="1",
                   QT_QUICK_BACKEND="software", XDG_SESSION_TYPE="wayland")
        sp.run(["dbus-run-session", "--", sys.executable, __file__, str(stage), "--nested"],
               cwd=base, env=env, check=True, timeout=55)


def check(stage):
    """测试真实插件和图形会话，虚拟供电事件只发给本次测试。"""
    import json
    import dbus
    import dbus.service
    from dbus.mainloop.glib import DBusGMainLoop
    from gi.repository import GLib
    DBusGMainLoop(set_as_default=True)
    os.environ["DBUS_SYSTEM_BUS_ADDRESS"] = os.environ["DBUS_SESSION_BUS_ADDRESS"]
    bus = dbus.SessionBus()
    loop = GLib.MainContext.default()

    class Supply(dbus.service.Object):
        @dbus.service.method("org.freedesktop.DBus.Properties", in_signature="ss", out_signature="v")
        def Get(self, iface, key):
            return dbus.Boolean(False)

        @dbus.service.signal("org.freedesktop.DBus.Properties", signature="sa{sv}as")
        def PropertiesChanged(self, interface, changed, invalid):
            pass

    supply = Supply(dbus.service.BusName("org.freedesktop.UPower", bus),
                    "/org/freedesktop/UPower")
    cli = str(stage / "bin/desktop-enhancer")
    effects = {"draginset", "screenpass", "softfocusrise", "wallfocus"}
    kwinrc = Path(os.environ["XDG_CONFIG_HOME"]) / "kwinrc"
    kwinrc.write_text("[Plugins]\ndesktop-enhancerEnabled=true\n"
                      "panellampEnabled=true\nmagiclampEnabled=false\nsquashEnabled=false\n" +
                      "".join(f"{name}Enabled=true\n" for name in effects))

    def query(target, method, *args):
        return sp.check_output(["qdbus6", "org.kde.KWin", target, method, *args], text=True, timeout=4).strip()

    def wait(seconds):
        start = time.monotonic()
        while time.monotonic() - start < seconds:
            while loop.pending():
                loop.iteration(False)
            time.sleep(0.02)

    def expect(names):
        """等到两次读回均符合预期。KWin 注册总线后仍会逐个加载脚本特效。"""
        deadline = time.monotonic() + 4
        matched = False
        while True:
            wait(0.12)
            active = set(query("/Effects", "org.kde.kwin.Effects.loadedEffects").splitlines()) & effects
            if active == names and matched:
                return
            if time.monotonic() >= deadline:
                raise AssertionError((active, names))
            matched = active == names

    def save(key, value):
        current = json.loads(sp.check_output([cli, "--read"]))
        next_profile = json.loads(json.dumps(current))
        if key == "magiclamp":
            next_profile[key] = value
        else:
            next_profile["options"][key] = value
        out = sp.check_output([cli, "--apply"], text=True, input=json.dumps({"expected":current,"next":next_profile}))
        assert json.loads(out) == next_profile
        wait(0.4)

    sp.run([cli,"--init"],check=True,stdout=sp.DEVNULL)
    with open("kwin.log","w") as log:
        server = sp.Popen(["kwin_wayland", "--virtual", "--output-count", "2", "--width", "1000", "--height","650",
                           "--no-lockscreen","--no-global-shortcuts","--no-kactivities","--socket","test-wayland"],
                          stdout=log, stderr=sp.STDOUT)
        try:
            for _ in range(100):
                if bus.name_has_owner("org.kde.KWin"):
                    break
                wait(0.05)
            expect(effects)
            assert query("/Scripting","org.kde.kwin.Scripting.isScriptLoaded","desktop-enhancer") == "true"
            # 核对实际加载的最小化动画，避免仅配置落盘而旧动画继续运行。
            for enabled in (False, True):
                save("magiclamp", enabled)
                loaded = set(query("/Effects", "org.kde.kwin.Effects.loadedEffects").splitlines())
                lamps = loaded & {"panellamp", "magiclamp", "squash"}
                assert lamps == ({"panellamp"} if enabled else set()), (enabled, lamps)
            print("Panel Lamp off / on passed", flush=True)
            for battery in (True,False):
                supply.PropertiesChanged("org.freedesktop.UPower", {"OnBattery":dbus.Boolean(battery)},[])
                expect(set() if battery else effects)
            print("UPower pause / restore passed",flush=True)
            # 分别切换四项动效，关闭整窗提亮时不应影响其他效果。
            for name in ("draginset", "screenpass", "softfocusrise", "wallfocus"):
                save(name, False)
                expect(effects - {name})
                save(name, True)
                expect(effects)
            print("Settings and script reload passed",flush=True)
            # 仅在私有合成器中切换全屏窗口。
            Path("player.qml").write_text('import QtQuick\nWindow { visible:true; visibility:Window.FullScreen; title:"Enhancer-Test" }')
            player=sp.Popen(["qml6","player.qml"],env=dict(os.environ,WAYLAND_DISPLAY="test-wayland",QT_QPA_PLATFORM="wayland"),
                            stdout=log,stderr=sp.STDOUT)
            try:
                wait(0.35)
                expect(set())
            finally:
                player.terminate()
                player.wait(5)
            expect(effects)
            print("Fullscreen pause / restore passed",flush=True)
        finally:
            server.terminate()
            server.wait(6)
            for line in Path("kwin.log").read_text().splitlines():
                if any(s in line for s in ["desktop-enhancer","TypeError","ReferenceError","DesktopPower","qml:"]):
                    print(line[:230])


if __name__ == "__main__":
    prefix = Path(sys.argv[1]).resolve()
    if sys.argv[2:] == ["--nested"]:
        assert Path.cwd() == Path.home() and Path.home().name.startswith("enhancer-check-")
        check(prefix)
    else:
        isolated(prefix)
