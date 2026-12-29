"""Orchestrate the actual source module in a separate Mutter session."""
import os, subprocess, time, signal
from pathlib import Path
from gi.repository import Gio, GLib
d=Path(os.environ["PROBE_DIR"])
assert d.name.startswith("mutter-source.") and Path(os.environ["XDG_RUNTIME_DIR"])==d/"runtime"
assert os.environ["HOME"]==str(d/"home") and not os.environ.get("DISPLAY")
bus=Gio.bus_get_sync(Gio.BusType.SESSION,None)
def monitors():
    return {m[0][0]:m for m in bus.call_sync("org.gnome.Mutter.DisplayConfig",
        "/org/gnome/Mutter/DisplayConfig","org.gnome.Mutter.DisplayConfig",
        "GetCurrentState",None,None,Gio.DBusCallFlags.NONE,5000,None).unpack()[1]}
before=monitors()
assert len(before)==1 and "Meta-0" in before
runner=Path(os.environ["MUTTER_SOURCE_BUILD"])
env=dict(os.environ,DISPLAY=os.environ["HOST_DISPLAY"],XAUTHORITY=os.environ["HOST_XAUTHORITY"])
assert env["DISPLAY"] and Path(env["XAUTHORITY"]).is_file()
args=[str(runner/"mutter-source-test"),str(runner/"appbridge-mutter-display.so")]
case=os.environ["MUTTER_SOURCE_CASE"]
if case=="dock":
    args=[str(runner.parent/"play-view-obs/dock-test"),str(runner/"appbridge-mutter-display.so")]
    env["QT_QPA_PLATFORM"]="offscreen"
elif case!="stop":args+=["--"+case]
p=None
with (d/"source.log").open("wb") as out:
    receiver=subprocess.Popen(args,env=env,stdout=out,stderr=subprocess.STDOUT)
try:
    for cycle in range(2 if case=="repeat" else 1):
        deadline=time.monotonic()+15
        while time.monotonic()<deadline:
            assert receiver.poll() is None,receiver.returncode
            after=monitors()
            new=set(after)-set(before)
            if new:break
            time.sleep(.05)
        assert len(new)==1 and all(after[k]==v for k,v in before.items())
        name=new.pop()
        assert any(m[1:4]==(1280,720,60.0) and m[-1].get("is-current") for m in after[name][1])
        assert "SOURCE_IDLE_PASS" in (d/"source.log").read_text()
        print("SOURCE_MONITOR_CREATED",name,"cycle",cycle+1,flush=True)
        with (d/f"client-{cycle}.log").open("wb") as out:
            p=subprocess.Popen(["/usr/bin/python3",str(Path(__file__).with_name("paint.py"))],stdout=out,stderr=subprocess.STDOUT,env=dict(os.environ,GDK_BACKEND="wayland"))
        if case=="lost":
            deadline=time.monotonic()+14
            while time.monotonic()<deadline:
                if "SOURCE_LOSS_READY" in (d/"source.log").read_text():break
                assert receiver.poll() is None
                time.sleep(.05)
            else:raise RuntimeError("No active loss gate")
            pid=int(os.environ["MUTTER_TEST_SHELL_PID"])
            argv=Path(f"/proc/{pid}/cmdline").read_bytes().split(b"\0")
            assert argv[0].endswith(b"gnome-shell") and b"--headless" in argv and b"appbridge-mutter" in argv
            os.kill(pid,signal.SIGTERM)
            break
        if case=="repeat" and cycle==0:
            deadline=time.monotonic()+15
            while time.monotonic()<deadline:
                if monitors()==before:break
                assert receiver.poll() is None
                time.sleep(.05)
            else:raise RuntimeError("First monitor not retired")
            print("SOURCE_FIRST_RETIRED",flush=True)
            if p.poll() is None:p.terminate();p.wait(timeout=5)
            p=None
    rc=receiver.wait(timeout=22)
    print("SOURCE_RECEIVER_EXIT",rc,flush=True)
    assert rc==0,rc
    if case!="lost":
        deadline=time.monotonic()+5
        while time.monotonic()<deadline:
            if monitors()==before:break
            time.sleep(.1)
        assert monitors()==before
    else:
        reply=bus.call_sync("org.freedesktop.DBus","/org/freedesktop/DBus","org.freedesktop.DBus","NameHasOwner",
            GLib.Variant("(s)",("org.gnome.Mutter.ScreenCast",)),None,Gio.DBusCallFlags.NONE,5000,None).unpack()
        assert reply==(False,),reply
    log=(d/"source.log").read_text()
    assert "SOURCE_DESTROY_PASS" in log
    if case in ("stop","repeat"):assert log.count("SOURCE_STOP_BLACK_PASS")== (2 if case=="repeat" else 1)
    if case=="lost":assert "SOURCE_LOSS_BLACK_PASS" in log
    if case=="dock":
        assert "DOCK_WIDGET_PASS" in log and "SOURCE_STOP_BLACK_PASS" in log
        assert "ACTIVE_SCENE_SAVED" in log and "SCENE_RELOAD_IDLE_PASS" in log
        assert log.count("Owned stream node")==1
    if case=="repeat":assert log.count("Owned stream node")==2 and log.count("rejected=0")==2
    assert "rejected=0" in log and "Owned stream node" in log
    print("SOURCE_SESSION_RETIRED_PASS",flush=True)
finally:
    if receiver.poll() is None:receiver.terminate();receiver.wait(timeout=5)
    if p is not None and p.poll() is None:p.terminate();p.wait(timeout=5)
