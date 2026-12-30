"""用临时用户目录及总线替身校验原子安装、回滚和中途恢复，不连接运行中的桌面。"""
from pathlib import Path
import os
import runpy
import sys
import tempfile
from unittest.mock import patch

stage = Path(sys.argv[1]).resolve()
switch = Path(__file__).resolve().parents[1] / "scripts/switch.py"
for interrupt in (False, True):
    with tempfile.TemporaryDirectory(prefix="enhancer-switch-") as tmp, patch.dict(
        os.environ, {"HOME":tmp, "XDG_CONFIG_HOME":tmp+"/.config", "DBUS_SESSION_BUS_ADDRESS":"unix:path="+tmp+"/missing"}
    ), patch("time.sleep"):
        mod = runpy.run_path(str(switch))
        cfg = mod["CONFIG"]
        local = mod["LOCAL"]
        cp = mod["copy_part"]
        flags = {key:"true" for key in mod["OLD"]}
        active = set(mod["OLD"])
        effects = set(mod["EFFECTS"])
        run_real = mod["run"]
        fail_next = [interrupt]
        for part in ("share/kwin/effects",):
            cp(stage/part,local/part)
        cp(stage/"share/desktop-enhancer"/mod["GAPS"],cfg/"systemd/user"/mod["GAPS"])
        for script in mod["OLD"]:
            (local/"share/kwin/scripts"/script).mkdir(parents=True)
        for key in flags:
            run_real("kwriteconfig6","--file","kwinrc","--group","Plugins","--key",key+"Enabled","true")
        original = local/"bin/plasma-window-gaps"
        original.parent.mkdir()
        original.write_text("original")
        for name in ("windowtitle","messageisland"):
            folder=local/("share/plasma/plasmoids/org.desktopenhancer."+name)
            folder.mkdir(parents=True)
            (folder/"old").write_text(name)

        def run(*args):
            if args[0]=="systemctl":
                if "show" in args: return "123"
                if "restart" in args and fail_next[0]:
                    fail_next[0]=False
                    raise RuntimeError("Test interruption")
                return "active"
            if args[0]=="qdbus6":
                method=args[3].split(".")[-1]
                if method=="loadedEffects": return "\n".join(effects)
                if method=="isEffectLoaded": return str(args[4] in effects).lower()
                if method=="isScriptLoaded": return str(args[4] in active).lower()
                if method=="unloadScript": active.remove(args[4])
                if method=="start": active.update(k for k,v in mod["read_flags"]().items() if v=="true")
                return ""
            return run_real(*args)

        mod["install"].__globals__["run"] = run
        real_read = Path.read_text
        def read(path,*args,**kwargs):
            if str(path)=="/proc/123/maps": return "libdesktop_plasma_runtime.so libwindowtitle.so libislandcore.so"
            return real_read(path,*args,**kwargs)
        with patch.object(Path,"read_text",read):
            try:
                mod["install"](stage)
                assert not interrupt and active == {mod["NAME"]}
                for name in ("LiquidGlass.qml", "GlassLayer.qml", "liquid.frag.qsb", "blur/libislandglass.so",
                             "state/qmldir", "state/Optics.qml", "palette/qmldir", "palette/Wallpaper.qml"):
                    assert (local/mod["GLASS"]/name).read_bytes() == (stage/mod["GLASS"]/name).read_bytes()
                mod["restore"](next(mod["STATE"].iterdir()))
            except RuntimeError as err:
                if not interrupt or str(err)!="Test interruption":
                    raise
        assert active==set(mod["OLD"])
        assert mod["read_flags"]()[mod["NAME"]]=="unset"
        assert original.read_text()=="original"
        assert not (local/"bin/desktop-enhancer").exists()
        assert not (local/mod["GLASS"]).exists()
        assert not (cfg/"desktop-enhancer.json").exists()
        for name in ("windowtitle","messageisland"):
            assert (local/("share/plasma/plasmoids/org.desktopenhancer."+name)/"old").read_text()==name
        print("Passed", "interruption" if interrupt else "install + restore")
