#!/usr/bin/env python3
"""Managed offline original-lazer Play View session, with optional local monitoring."""
import argparse
import fcntl
import json
import os
from pathlib import Path
import re
import resource
import signal
import shutil
import subprocess
import sys
import tempfile
import time
import uuid

ROOT=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(ROOT))
from linux_virtual_display import node_serial
from gpu_preflight import assess_driver
from play_lease import PlayLease
from appimage_cache import default_cache, digest, prepare_appimage, tree_digest

def run(*args):
    return subprocess.check_output(args,text=True,timeout=8).strip()

def pulse(kind):
    return json.loads(run("pactl","-f","json","list",kind))

def monitor_latency(value):
    try:
        n=int(value)
    except (ValueError,TypeError):
        raise ValueError("Monitor latency must be an integer from 20 to 300 ms") from None
    if not 20<=n<=300 or str(n)!=str(value):
        raise ValueError("Monitor latency must be an integer from 20 to 300 ms")
    return n

def monitor_route(sinks,sources,inputs,outputs,private,target,module):
    if private==target:return False
    a=[s["index"] for s in sinks if s.get("name")==target]
    b=[s["index"] for s in sources if s.get("name")==private+".monitor"]
    i=[s.get("sink") for s in inputs if str(s.get("owner_module"))==str(module)]
    o=[s.get("source") for s in outputs if str(s.get("owner_module"))==str(module)]
    return len(a)==len(b)==1 and i==a and o==b

def select_video(log,info,before):
    ids=set(re.findall(r"stream available on node ID: (\d+)",log))
    if len(ids)!=1:raise ValueError("Missing or ambiguous compositor node")
    serial=node_serial(info)
    if serial in before:raise ValueError("Compositor node predates this session")
    return serial

def stage_imports(directory,paths):
    """Stock client may consume imported archives. Give it copies only."""
    if len(paths)>16:raise ValueError("At most 16 import files per launch")
    if not paths:return []
    sources=[Path(p).expanduser().resolve(strict=True) for p in paths]
    if any(not p.is_file() or p.suffix.lower() not in (".osz",".osr") for p in sources):
        raise ValueError("Only local .osz beatmaps and .osr replays can be imported")
    if sum(p.stat().st_size for p in sources)>256*1024*1024:
        raise ValueError("Import copies exceed 256 MiB")
    dest=directory/"imports";dest.mkdir(mode=0o700)
    result=[]
    for i,p in enumerate(sources):
        copy=dest/f"{i:02d}{p.suffix.lower()}"
        shutil.copyfile(p,copy);result.append(copy)
    return result

def game_command(directory,profile,sink,app_id,seconds,imports=(),*,app_tree=None):
    app_tree=directory/"app" if app_tree is None else app_tree
    game=["/usr/lib/extensions/vulkan/gamescope/bin/gamescope","--backend","sdl","--prefer-vk-device","1002:164e",
          "-w","1280","-h","720","-W","1280","-H","720","-r","144","-o","144","--","sh","-c",
          'export HOME="$2/home" XDG_CONFIG_HOME="$2/config" XDG_DATA_HOME="$2/data" XDG_CACHE_HOME="$2/cache"; export SDL_VIDEODRIVER=x11 __NV_PRIME_RENDER_OFFLOAD=1 __VK_LAYER_NV_optimus=NVIDIA_only; unset __EGL_VENDOR_LIBRARY_FILENAMES; session="$1"; app="$3"; seconds="$4"; shift 4; if [ "$seconds" = 0 ]; then "$app" "$@"; else timeout -k 2 "$seconds" "$app" "$@"; fi; rc=$?; printf "%s\\n" "$rc" > "$session/child-exit.txt"; exit "$rc"',
          "app",str(directory),str(profile),str(app_tree/"AppRun"),str(seconds),*map(str,imports)]
    return ["flatpak","run","--unshare=network","--socket=x11","--socket=pulseaudio","--device=dri","--filesystem=xdg-run/pipewire-0",
            f"--filesystem={directory}",f"--filesystem={app_tree}:ro",f"--filesystem={profile}",
            *["--unset-env="+x for x in ("LD_PRELOAD","VK_INSTANCE_LAYERS","VK_ADD_LAYER_PATH","VK_LAYER_PATH","OBS_VKCAPTURE","OBS_VKCAPTURE_NAME","APPBRIDGE_CAPTURE_SOCKET","APPBRIDGE_PCM_BUS","PIPEWIRE_QUANTUM")],
            "--env=DISABLE_OBS_VKCAPTURE=1",f"--env=SDL_APP_ID={app_id}",f"--env=SDL_VIDEO_X11_WMCLASS={app_id}",
            "--env=__EGL_VENDOR_LIBRARY_FILENAMES=/usr/lib/x86_64-linux-gnu/GL/glvnd/egl_vendor.d/50_mesa.json",f"--env=PULSE_SINK={sink}",
            "--command=sh","org.freedesktop.Platform//26.08","-c",'exec "$@"',"compositor",*game]

def save(path,data):
    tmp=path.with_suffix(".tmp")
    tmp.write_text(json.dumps(data,indent=2)+"\n")
    os.replace(tmp,path)

def stop(p):
    if p and p.poll() is None:
        # Only our newly created process group, not other Flatpak instances.
        try:os.killpg(p.pid,signal.SIGTERM)
        except ProcessLookupError:pass
        try:p.wait(timeout=5)
        except subprocess.TimeoutExpired:
            try:os.killpg(p.pid,signal.SIGKILL)
            except ProcessLookupError:pass
            p.wait(timeout=3)

def argument_parser():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--appimage",type=Path,required=True)
    p.add_argument("--monitor",help="Explicit physical Pulse sink name, or default (otherwise silent)")
    p.add_argument("--monitor-latency-ms",default="60",help="Requested loopback latency, 20–300 ms (default 60; not physical latency)")
    p.add_argument("--seconds",type=int,default=0,help="Bounded test duration; 0 means close the game to end")
    p.add_argument("--import",dest="imports",action="append",type=Path,default=[],help="Copy a local .osz or .osr into the private client for native import (repeatable)")
    p.add_argument("--fresh",action="store_true",help="Use a disposable private profile instead of the persistent offline profile")
    p.add_argument("--native-fence",action=argparse.BooleanOptionalAction,default=False,
                   help="Request event-driven EGL completion with automatic polling fallback (experimental).")
    return p

def main():
    p=argument_parser()
    args=p.parse_args()
    try:latency=monitor_latency(args.monitor_latency_ms)
    except ValueError as exc:p.error(str(exc))
    if not args.monitor and latency!=60:p.error("--monitor-latency-ms requires --monitor")
    if not 0<=args.seconds<=3600:p.error("Seconds must be 0–3600")
    app=args.appimage.expanduser().resolve(strict=True)
    if not app.is_file() or not os.access(app,os.X_OK):p.error("Original executable AppImage required")
    if not os.environ.get("DISPLAY") or not os.environ.get("XDG_RUNTIME_DIR"):p.error("Active X11/PipeWire session required")
    if subprocess.run(["pgrep","-x","osu!"],stdout=subprocess.DEVNULL).returncode==0:p.error("Close existing osu! first")
    root=ROOT/"build";root.mkdir(exist_ok=True)
    lock=(root/"display-timing.lock").open("a")
    try:fcntl.flock(lock,fcntl.LOCK_EX|fcntl.LOCK_NB)
    except BlockingIOError:
        lock.close();p.error("Another AppBridge display session or qualification is active")
    d=Path(tempfile.mkdtemp(prefix="play-session.",dir=root))
    print("SESSION="+str(d),flush=True)
    state={"state":"starting","session":str(d),"offline":True,"native_fence":args.native_fence}
    path=d/"endpoint.json"
    save(path,state)
    modules=[];producer=None;out=None;lease=None
    result=1
    def interrupted(*_):raise KeyboardInterrupt
    signal.signal(signal.SIGTERM,interrupted)
    try:
        lease=PlayLease(Path(os.environ['XDG_RUNTIME_DIR']))
        lease.__enter__()
        resource.setrlimit(resource.RLIMIT_CORE,(0,0))
        q=subprocess.run(["nvidia-smi","--query-gpu=driver_version","--format=csv,noheader"],capture_output=True,text=True,timeout=5)
        driver=assess_driver(Path("/sys/module/nvidia/version").read_text(),q.returncode,q.stdout,q.stderr)
        save(d/"gpu-preflight.json",driver)
        if not driver["pass"]:raise RuntimeError(driver["error"])
        profile=d/"profile" if args.fresh else Path.home()/".local/share/appbridge/play-view/profile"
        if profile.is_symlink():raise RuntimeError("Profile cannot be a symlink")
        profile.mkdir(parents=True,exist_ok=True,mode=0o700)
        for name in ("home","config","data","data/osu","cache"):
            part=profile/name
            if part.is_symlink():raise RuntimeError("Managed profile contains a symlink: "+name)
            part.mkdir(exist_ok=True,mode=0o700)
        ini=profile/"data/osu/framework.ini"
        if ini.is_symlink():raise RuntimeError("Managed framework.ini cannot be a symlink")
        if not ini.exists():ini.write_text("Renderer = Deferred_Vulkan\nWindowMode = Windowed\nWindowedSize = 1280x720\n")
        cached=prepare_appimage(app,default_cache(),d/"extract.log")
        original=cached.source_sha256
        framework=cached.tree/"usr/bin/osu.Framework.dll"
        original_framework=digest(framework)
        state.update(appimage_cache_hit=cached.hit,appimage_cache_tree=str(cached.tree),
                     appimage_tree_sha256=cached.tree_sha256)
        default=run("pactl","get-default-sink")
        target=default if args.monitor=="default" else args.monitor
        if target and (target.startswith("appbridge_") or target not in [s.get("name") for s in pulse("sinks")]):
            raise ValueError("Monitor must be an existing non-AppBridge output")
        sink="appbridge_play_view_"+uuid.uuid4().hex[:16]
        modules.append(int(run("pactl","load-module","module-null-sink","sink_name="+sink,"sink_properties=device.description=AppBridgePlayView")))
        if target:
            modules.append(int(run("pactl","load-module","module-loopback","source="+sink+".monitor","sink="+target,f"latency_msec={latency}","source_dont_move=true","sink_dont_move=true")))
            deadline=time.monotonic()+5
            while not monitor_route(pulse("sinks"),pulse("sources"),pulse("sink-inputs"),pulse("source-outputs"),sink,target,modules[-1]):
                if time.monotonic()>=deadline:raise RuntimeError("Monitor route did not verify")
                time.sleep(.1)
        if run("pactl","get-default-sink")!=default:raise RuntimeError("Default output changed unexpectedly")
        before={str(x.get("info",{}).get("props",{}).get("object.serial")) for x in json.loads(run("pw-dump")) if x.get("type")=="PipeWire:Interface:Node"}
        imported=stage_imports(d,args.imports)
        app_id="org.appbridge.PlaySession."+uuid.uuid4().hex
        out=(d/"producer.log").open("wb")
        producer=subprocess.Popen(game_command(d,profile,sink,app_id,args.seconds,imported,app_tree=cached.tree),stdout=out,stderr=subprocess.STDOUT,start_new_session=True)
        deadline=time.monotonic()+15
        while time.monotonic()<deadline:
            log=(d/"producer.log").read_text(errors="replace")
            ids=set(re.findall(r"stream available on node ID: (\d+)",log))
            if len(ids)>1:raise RuntimeError("Ambiguous video node")
            if ids:
                info=run("pw-cli","info",next(iter(ids)))
                serial=select_video(log,info,before)
                (d/"node.txt").write_text(info+"\n")
                break
            if producer.poll() is not None:raise RuntimeError("Compositor exited before endpoint")
            time.sleep(.1)
        else:raise RuntimeError("Video endpoint timeout")
        state.update(state="ready",requested_imports=len(imported),video_serial=serial,audio_sink=sink,monitor_target=target,monitor_verified=bool(target),monitor_requested_ms=latency if target else None,default_sink=default,profile=str(profile),appimage_sha256=original,framework_sha256=original_framework,
                     obs_video={"id":"appbridge_virtual_display","settings":{"serial":serial,"diagnostic_vulkan":True,"diagnostic_native_fence":args.native_fence}},
                     obs_audio={"id":"pipewire_audio_output_capture","settings":{"TargetName":sink,"TargetId":0}})
        lease.publish(serial,sink,native_fence=args.native_fence)
        save(path,state)
        print(json.dumps(state,indent=2),flush=True)
        rc=producer.wait(timeout=args.seconds+20 if args.seconds else None)
        child=int((d/"child-exit.txt").read_text().strip())
        state.update(producer_exit=rc,child_exit=child,original_hashes_pass=digest(app)==original and digest(framework)==original_framework and tree_digest(cached.tree)==cached.tree_sha256)
        result=0 if rc==0 and child in ((0,124) if args.seconds else (0,)) and state["original_hashes_pass"] else 1
    except (OSError,ValueError,RuntimeError,subprocess.SubprocessError,KeyboardInterrupt) as exc:
        state["error"]=str(exc) or "Interrupted"
    finally:
        errors=[]
        if lease is not None and lease.fd is not None:
            try:lease.__exit__(None,None,None)
            except OSError as exc:errors.append(str(exc))
        try:stop(producer)
        except (OSError,subprocess.SubprocessError) as exc:errors.append(str(exc))
        if out:out.close()
        for module in reversed(modules):
            try:run("pactl","unload-module",str(module))
            except (OSError,subprocess.SubprocessError) as exc:errors.append(str(exc))
        state.update(state="closed",cleanup_errors=errors)
        if errors:result=1
        state["pass"]=result==0
        save(path,state)
        print(json.dumps(state,indent=2),flush=True)
        lock.close()
    return result

if __name__=="__main__":raise SystemExit(main())
