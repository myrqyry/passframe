"""Independent nested display. Native Wayland and optional authenticated X11 clients; no host monitor."""
import argparse
import fcntl
import json
import os
from pathlib import Path
import re
import resource
import select
import signal
import stat
import subprocess
import sys
import tempfile
import time
import uuid

from play_session import ROOT, run, pulse, select_video, save, stop, monitor_route
from play_lease import PlayLease
from gpu_preflight import assess_driver
from nested_x11 import validate_x11, start_xwayland

def compositor_command(d,wl):
    return ["flatpak","run","--unshare=network","--socket=x11","--device=dri",
            "--filesystem=xdg-run/pipewire-0",f"--filesystem={d}",f"--filesystem={wl}",
            "--env=__EGL_VENDOR_LIBRARY_FILENAMES=/usr/lib/x86_64-linux-gnu/GL/glvnd/egl_vendor.d/50_mesa.json",
            "--unset-env=LD_PRELOAD","--unset-env=VK_INSTANCE_LAYERS","--unset-env=VK_LAYER_PATH","--unset-env=VK_ADD_LAYER_PATH",
            "--command=sh","org.freedesktop.Platform//26.08","-c",
            'export PIPEWIRE_RUNTIME_DIR="$XDG_RUNTIME_DIR"; export XDG_RUNTIME_DIR="$2"; exec /usr/lib/extensions/vulkan/gamescope/bin/gamescope --backend sdl --expose-wayland --prefer-vk-device 1002:164e -w 1280 -h 720 -W 1280 -H 720 -r 144 -o 144 -- sh -c \'printf "%s\\n" "$WAYLAND_DISPLAY" > "$1/display"; while [ ! -f "$1/stop" ]; do sleep .1; done\' child "$1"',
            "display",str(d),str(wl)]

def client_env(env,endpoint,x11=False):
    result=dict(env)
    result.pop("DISPLAY",None)
    result.pop("WAYLAND_SOCKET",None)
    if x11:
        if not endpoint.get("x11_display") or endpoint["x11_display"]==env.get("DISPLAY","").split(".")[0]:
            raise ValueError("No independent X11 display (start with --x11)")
        result.pop("WAYLAND_DISPLAY",None)
        result.update(DISPLAY=endpoint["x11_display"],XAUTHORITY=endpoint["x11_authority"],PULSE_SINK=endpoint["audio_sink"],
                      QT_QPA_PLATFORM="xcb",GDK_BACKEND="x11",SDL_VIDEODRIVER="x11")
        return result
    result.update(WAYLAND_DISPLAY=endpoint["wayland_socket"],PULSE_SINK=endpoint["audio_sink"],
                  QT_QPA_PLATFORM="wayland",GDK_BACKEND="wayland",SDL_VIDEODRIVER="wayland")
    return result

def read_live(root):
    root=Path(root)
    d=root/"appbridge-play-view"
    for p in (root,d):
        if not PlayLease.private(p.lstat(),stat.S_ISDIR):raise ValueError("Unsafe runtime directory")
    def read(name,limit):
        fd=os.open(d/name,os.O_RDONLY|os.O_NOFOLLOW|os.O_NONBLOCK|os.O_CLOEXEC)
        try:
            if not PlayLease.private(os.fstat(fd),stat.S_ISREG):raise ValueError("Unsafe endpoint")
            data=os.read(fd,limit+1)
            if len(data)>limit:raise ValueError("Oversized endpoint")
            return data
        finally:os.close(fd)
    fd=os.open(d/"lease",os.O_RDONLY|os.O_NOFOLLOW|os.O_NONBLOCK|os.O_CLOEXEC)
    try:
        if not PlayLease.private(os.fstat(fd),stat.S_ISREG):raise ValueError("Unsafe lease")
        def active():
            try:fcntl.flock(fd,fcntl.LOCK_SH|fcntl.LOCK_NB)
            except BlockingIOError:return
            raise ValueError("No live display")
        active()
        try:e=json.loads(read("display.json",4096))
        except (OSError,ValueError) as exc:raise ValueError("No independent display endpoint") from exc
        serial,sink=e["video_serial"],e["audio_sink"]
        if not re.fullmatch(r"[1-9][0-9]{0,19}",serial) or not re.fullmatch(r"appbridge_play_view_[0-9a-f]{16}",sink):
            raise ValueError("Invalid endpoint")
        if read("endpoint",128)!=(serial+"\n"+sink+"\n").encode():raise ValueError("Endpoint changed")
        p=Path(e["wayland_socket"])
        if p.parent.parent!=d or not p.parent.name.startswith("wl.") or not re.fullmatch(r"gamescope-[0-9]+",p.name):
            raise ValueError("Invalid Wayland socket")
        if not PlayLease.private(p.parent.lstat(),stat.S_ISDIR) or not stat.S_ISSOCK(p.lstat().st_mode) or p.lstat().st_uid!=os.geteuid():
            raise ValueError("Invalid Wayland endpoint")
        if "x11_display" in e or "x11_authority" in e:validate_x11(e,p.parent)
        active()
        return e
    finally:os.close(fd)

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--seconds",type=int,default=0,help="Bounded diagnostic duration, 0 until stopped")
    p.add_argument("--owner-stdin",action="store_true",help="Retire when owning frontend closes stdin")
    p.add_argument("--x11",action="store_true",help="Expose a separate authenticated nested XWayland server")
    p.add_argument("--monitor",choices=["default"],help="Optional physical audio output")
    args=p.parse_args()
    if not 0<=args.seconds<=3600:p.error("Invalid duration")
    if not os.environ.get("DISPLAY") or not os.environ.get("XDG_RUNTIME_DIR"):p.error("Active X11 session required")
    root=ROOT/"build";root.mkdir(exist_ok=True)
    lock=(root/"display-timing.lock").open("a")
    try:fcntl.flock(lock,fcntl.LOCK_EX|fcntl.LOCK_NB)
    except BlockingIOError:p.error("Another AppBridge session is active")
    d=Path(tempfile.mkdtemp(prefix="independent-display.",dir=root))
    print("SESSION="+str(d),flush=True)
    state={"state":"starting","backend":"nested-wayland","host_monitor":False}
    save(d/"endpoint.json",state)
    modules=[];producer=None;xserver=None;lease=None;wl=None;manifest=None;errors=[];result=1
    stopping=False
    def interrupted(*_):
        nonlocal stopping
        stopping=True
    signal.signal(signal.SIGTERM,interrupted);signal.signal(signal.SIGINT,interrupted)
    try:
        resource.setrlimit(resource.RLIMIT_CORE,(0,0))
        lease=PlayLease(Path(os.environ["XDG_RUNTIME_DIR"]))
        lease.__enter__()
        manifest=lease.directory/"display.json"
        manifest.unlink(missing_ok=True)
        wl=tempfile.TemporaryDirectory(prefix="wl.",dir=lease.directory)
        q=subprocess.run(["nvidia-smi","--query-gpu=driver_version","--format=csv,noheader"],capture_output=True,text=True,timeout=5)
        driver=assess_driver(Path("/sys/module/nvidia/version").read_text(),q.returncode,q.stdout,q.stderr)
        save(d/"gpu-preflight.json",driver)
        if not driver["pass"]:raise RuntimeError(driver["error"])
        default=run("pactl","get-default-sink")
        sink="appbridge_play_view_"+uuid.uuid4().hex[:16]
        modules.append(int(run("pactl","load-module","module-null-sink","sink_name="+sink,"sink_properties=device.description=AppBridgeDisplay")))
        if args.monitor:
            if default.startswith("appbridge_"):raise ValueError("Invalid monitor output")
            modules.append(int(run("pactl","load-module","module-loopback","source="+sink+".monitor","sink="+default,"latency_msec=60","source_dont_move=true","sink_dont_move=true")))
            deadline=time.monotonic()+5
            while not monitor_route(pulse("sinks"),pulse("sources"),pulse("sink-inputs"),pulse("source-outputs"),sink,default,modules[-1]):
                if time.monotonic()>=deadline:raise RuntimeError("Monitor route unavailable")
                time.sleep(.1)
        if run("pactl","get-default-sink")!=default:raise RuntimeError("Default sink changed")
        before={str(x.get("info",{}).get("props",{}).get("object.serial")) for x in json.loads(run("pw-dump")) if x.get("type")=="PipeWire:Interface:Node"}
        with (d/"producer.log").open("wb") as out:
            producer=subprocess.Popen(compositor_command(d,Path(wl.name)),stdout=out,stderr=subprocess.STDOUT,start_new_session=True)
            deadline=time.monotonic()+15
            while time.monotonic()<deadline and not stopping:
                if producer.poll() is not None:raise RuntimeError("Compositor exited before ready")
                log=(d/"producer.log").read_text(errors="replace")
                ids=set(re.findall(r"stream available on node ID: (\d+)",log))
                if len(ids)>1:raise RuntimeError("Ambiguous video node")
                if ids and (d/"display").exists():
                    w=(d/"display").read_text().strip()
                    if re.fullmatch(r"gamescope-[0-9]+",w) and (Path(wl.name)/w).is_socket():
                        serial=select_video(log,run("pw-cli","info",next(iter(ids))),before)
                        break
                time.sleep(.1)
            else:raise RuntimeError("Display startup interrupted or timed out")
            state.update(state="ready",video_serial=serial,audio_sink=sink,wayland_socket=str(Path(wl.name)/w),monitor_target=default if args.monitor else None)
            if args.x11:
                xserver,xinfo=start_xwayland(Path(state["wayland_socket"]),d)
                state.update(xinfo)
            fd,tmp=tempfile.mkstemp(dir=lease.directory,prefix="display.")
            with os.fdopen(fd,"w") as f:json.dump(state,f)
            os.replace(tmp,manifest)
            lease.publish(serial,sink)
            save(d/"endpoint.json",state)
            print(json.dumps(state),flush=True)
            deadline=time.monotonic()+args.seconds if args.seconds else float("inf")
            while producer.poll() is None and not stopping and time.monotonic()<deadline:
                if xserver and xserver.poll() is not None:raise RuntimeError("Nested X11 server exited")
                if args.owner_stdin:
                    readable,_,_=select.select([sys.stdin],[],[],.1)
                    if readable and not os.read(sys.stdin.fileno(),4096):break
                else:time.sleep(.1)
            # Retire X11 before its compositor; clients may receive disconnect.
            if xserver:stop(xserver);xserver=None
            (d/"stop").touch()
            rc=producer.wait(timeout=8)
            state["producer_exit"]=rc
            result=0 if rc==0 else 1
    except (OSError,ValueError,RuntimeError,subprocess.SubprocessError) as exc:state["error"]=str(exc)
    finally:
        if manifest is not None:manifest.unlink(missing_ok=True)
        if lease is not None and lease.fd is not None:
            try:lease.__exit__(None,None,None)
            except OSError as exc:errors.append(str(exc))
        try:stop(xserver)
        except (OSError,subprocess.SubprocessError) as exc:errors.append(str(exc))
        try:stop(producer)
        except (OSError,subprocess.SubprocessError) as exc:errors.append(str(exc))
        if wl is not None:wl.cleanup()
        for m in reversed(modules):
            try:run("pactl","unload-module",str(m))
            except (OSError,subprocess.SubprocessError) as exc:errors.append(str(exc))
        state.update(state="closed",cleanup_errors=errors,**{"pass":result==0 and not errors})
        save(d/"endpoint.json",state)
        print(json.dumps(state),flush=True)
        lock.close()
    return 0 if state["pass"] else 1

def launch():
    p=argparse.ArgumentParser(description="Launch an application on the live nested display")
    p.add_argument("--x11",action="store_true",help="Use authenticated nested X11 instead of Wayland")
    p.add_argument("command",nargs=argparse.REMAINDER)
    a=p.parse_args()
    cmd=a.command
    if cmd[:1]==["--"]:cmd=cmd[1:]
    if not cmd:p.error("Specify a Wayland-capable application")
    try:
        endpoint=read_live(os.environ["XDG_RUNTIME_DIR"])
        os.execvpe(cmd[0],cmd,client_env(os.environ,endpoint,x11=a.x11))
    except (OSError,ValueError,KeyError) as exc:p.error(str(exc))

if __name__=="__main__":
    if sys.argv[1:2]==["run"]:
        sys.argv.pop(1);launch()
    raise SystemExit(main())
