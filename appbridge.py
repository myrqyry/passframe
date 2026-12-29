#!/usr/bin/env python3
"""Opt-in application capture launcher; no changes to game configuration."""
import argparse
import json
import os
import re
import stat
import shutil
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parent

def append_env(env, key, value, sep=":"):
    entries = env.get(key, "").split(sep)
    if str(value) not in entries:
        entries.append(str(value))
    return sep.join(filter(None, entries))

def required(path):
    if not path.is_file():
        raise ValueError(f"Capture dependency missing: {path}; run scripts/build-deps.sh")
    return path

def launch_env(prefix, backend, env, arch="64"):
    libdir = prefix / ("lib32" if arch == "32" else "lib")
    if backend == "gl":
        library = required(libdir / "libobs_glcapture.so")
        return {"LD_PRELOAD": append_env(env, "LD_PRELOAD", library),
                "DISABLE_OBS_VKCAPTURE": "1"}
    required(libdir / "libVkLayer_obs_vkcapture.so")
    manifests = prefix / "share/vulkan/implicit_layer.d"
    required(manifests / f"obs_vkcapture_{arch}.json")
    return {"VK_ADD_LAYER_PATH": append_env(env, "VK_ADD_LAYER_PATH", manifests),
            "VK_INSTANCE_LAYERS": append_env(env, "VK_INSTANCE_LAYERS", f"VK_LAYER_OBS_vkcapture_{arch}"),
            "OBS_VKCAPTURE": "1", "DISABLE_OBS_VKCAPTURE": "0"}

def capture_identity(name, socket_path):
    overrides = {}
    if name is not None:
        if not re.fullmatch(r"[A-Za-z0-9_.-]{1,47}", name):
            raise ValueError("Capture name must be 1–47 ASCII letters, digits, dots, hyphens or underscores")
        overrides["OBS_VKCAPTURE_NAME"] = name
    if socket_path is not None:
        p = Path(socket_path)
        if not p.is_absolute() or len(os.fsencode(socket_path)) >= 108 or p.name in ("", ".", "..") or p.parent == p:
            raise ValueError("Capture socket must be a short absolute path")
        info = p.parent.lstat()
        if not stat.S_ISDIR(info.st_mode) or info.st_uid != os.geteuid() or info.st_mode & 0o077:
            raise ValueError("Capture socket parent must be a private directory owned by the current user")
        overrides["APPBRIDGE_CAPTURE_SOCKET"] = socket_path
    return overrides

def profile_path(directory, name):
    if not re.fullmatch(r"[A-Za-z0-9_-]{1,47}", name):
        raise ValueError("Profile ID must contain only ASCII letters, digits, hyphens or underscores")
    return directory / (name + ".json")

def validate_profile(p):
    keys={"version","backend","arch","capture_name","audio_name","argv"}
    if not isinstance(p,dict) or set(p)!=keys or type(p["version"]) is not int or p["version"]!=1:
        raise ValueError("Unsupported profile format")
    if p["backend"] not in ("gl","vulkan") or p["arch"] not in ("32","64"):
        raise ValueError("Invalid profile renderer or producer architecture")
    if not isinstance(p["capture_name"],str) or not p["capture_name"]:
        raise ValueError("Missing profile capture label")
    capture_identity(p["capture_name"],None)
    if not isinstance(p["audio_name"],str) or not p["audio_name"].strip() or len(p["audio_name"])>128 or any(ord(c)<32 for c in p["audio_name"]):
        raise ValueError("Invalid audio selection label")
    cmd=p["argv"]
    if not isinstance(cmd,list) or not cmd or any(not isinstance(x,str) or "\0" in x for x in cmd):
        raise ValueError("Invalid profile command")
    if not Path(cmd[0]).is_absolute() or not Path(cmd[0]).is_file() or not os.access(cmd[0],os.X_OK):
        raise ValueError("Profile executable missing or not executable: "+cmd[0])
    return p

def read_profile(directory,name):
    path=profile_path(directory,name)
    if path.is_symlink() or not path.is_file() or path.stat().st_size>65536:
        raise ValueError("Missing or invalid profile: "+name)
    return validate_profile(json.loads(path.read_text()))

def desktop_quote(s):
    # Freedesktop Exec quoting: escape reserved characters, then the
    # desktop-entry string escaping layer; percent is a field-code prefix.
    if not s or any(ord(c)<32 for c in s):raise ValueError("Invalid desktop launcher path")
    s=s.replace("%","%%")
    s="".join("\\"+c if c in '\\"$`' else c for c in s)
    return '"'+s.replace("\\","\\\\")+'"'

def desktop_entry(name,directory,prefix,p):
    # Only fixed options and validated profile ID; the application argv
    # stays in JSON, never interpolated into a shell command.
    exe=" ".join(desktop_quote(str(x)) for x in (Path(sys.executable).resolve(),ROOT/"appbridge.py","--prefix",prefix.resolve(),"--profiles-dir",directory.resolve()))
    return ("[Desktop Entry]\nType=Application\nName=AppBridge - "+name+
            "\nComment=Launch application with GPU capture for OBS\nExec="+exe+" profile run "+name+
            "\nTerminal=false\nIcon=applications-games\nCategories=Game;\n")

def main():
    # Keep Play View separate from the direct capture/profile path.
    if sys.argv[1:2]==["play"]:
        os.execv(sys.executable,[sys.executable,str(ROOT/"adapters/linux-display/play_session.py"),*sys.argv[2:]])
    if sys.argv[1:2] in (["display"],["display-run"]):
        extra=["run"] if sys.argv[1]=="display-run" else []
        os.execv(sys.executable,[sys.executable,str(ROOT/"adapters/linux-display/independent_display.py"),*extra,*sys.argv[2:]])
    if sys.argv[1:2]==["qualify-gameplay"]:
        os.execv("/bin/bash",["bash",str(ROOT/"adapters/linux-display/qualify_native_gameplay.sh"),*sys.argv[2:]])
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--prefix", type=Path, default=ROOT / ".deps/prefix")
    parser.add_argument("--profiles-dir",type=Path,default=Path(os.environ.get("XDG_CONFIG_HOME",str(Path.home()/".config")))/"appbridge/profiles")
    sub = parser.add_subparsers(dest="action", required=True)
    sub.add_parser("qualify-gameplay",help="Offline replay capture and decoded hitsound qualification")
    sub.add_parser("display",help="Independent nested Wayland display")
    sub.add_parser("display-run",help="Launch a native Wayland application on the active display")
    sub.add_parser("play",help="Offline original-lazer Play View (run appbridge play --help)")
    launch = sub.add_parser("launch")
    launch.add_argument("--backend", choices=["gl", "vulkan"], required=True)
    launch.add_argument("--arch", choices=["32", "64"], default="64", help="Native producer bitness (not host OBS bitness)")
    launch.add_argument("--name", help="Stable application capture label (ASCII, up to 47 characters)")
    launch.add_argument("--socket", help="Private endpoint; requires the matching private capture build")
    launch.add_argument("--dry-run", action="store_true")
    launch.add_argument("command", nargs=argparse.REMAINDER)
    profile=sub.add_parser("profile",help="Saved opt-in application launch profiles")
    actions=profile.add_subparsers(dest="profile_action",required=True)
    add=actions.add_parser("add")
    add.add_argument("profile_id")
    add.add_argument("--backend",choices=("gl","vulkan"),required=True)
    add.add_argument("--arch",choices=("32","64"),default="64")
    add.add_argument("--capture-name",required=True)
    add.add_argument("--audio-name",required=True)
    add.add_argument("command",nargs="+")
    for verb in ("show","run","desktop"):
        action=actions.add_parser(verb);action.add_argument("profile_id")
        if verb=="run":
            action.add_argument("--dry-run",action="store_true")
            action.add_argument("--socket")
    actions.add_parser("list")
    args = parser.parse_args()
    if args.action=="profile":
        try:
            directory=args.profiles_dir.expanduser()
            if args.profile_action=="list":
                names=[]
                for f in directory.glob("*.json"):
                    if re.fullmatch(r"[A-Za-z0-9_-]{1,47}",f.stem) and not f.is_symlink() and f.is_file():
                        names.append(f.stem)
                print(json.dumps(sorted(names)));return 0
            path=profile_path(directory,args.profile_id)
            if args.profile_action=="add":
                command=args.command
                if not command:raise ValueError("Missing application command")
                exe=shutil.which(command[0])
                if not exe:raise ValueError("Application executable not found: "+command[0])
                # Preserve argv[0] spelling for symlink-dependent applications.
                command=[os.path.abspath(exe),*command[1:]]
                p=validate_profile(dict(version=1,backend=args.backend,arch=args.arch,capture_name=args.capture_name,audio_name=args.audio_name,argv=command))
                directory.mkdir(mode=0o700,parents=True,exist_ok=True)
                with path.open("x") as f:json.dump(p,f,indent=2);f.write("\n")
                print(str(path));return 0
            p=read_profile(directory,args.profile_id)
            if args.profile_action=="show":
                print(json.dumps(p,indent=2));return 0
            if args.profile_action=="desktop":
                print(desktop_entry(args.profile_id,directory,args.prefix,p),end="");return 0
            args.command=p["argv"];args.backend=p["backend"];args.arch=p["arch"];args.name=p["capture_name"]
        except (ValueError,OSError,TypeError) as error:
            print(error,file=sys.stderr);return 2
    command = args.command
    if command and command[0] == "--":
        command = command[1:]
    if not command:
        parser.error("an application command is required")
    try:
        overrides = launch_env(args.prefix.resolve(), args.backend, os.environ, args.arch)
        private_socket = args.socket if args.socket is not None else os.environ.get("APPBRIDGE_CAPTURE_SOCKET")
        if private_socket is not None:
            if args.arch != "64" or not (args.prefix.resolve() / "appbridge-private-endpoint").is_file():
                raise ValueError("Private endpoint requires the 64-bit private capture build; run scripts/build-private-capture.sh")
        overrides.update(capture_identity(args.name, private_socket))
        # The upstream implicit-layer disable switch is presence/value dependent.
        # Explicitly remove inherited disable on Vulkan rather than setting it.
        if args.backend == "vulkan":
            overrides.pop("DISABLE_OBS_VKCAPTURE", None)
        if args.dry_run:
            print(json.dumps({"argv": command, "env": overrides}))
            return 0
        env = dict(os.environ)
        if args.backend == "vulkan":
            env.pop("DISABLE_OBS_VKCAPTURE", None)
        env.update(overrides)
        os.execvpe(command[0], command, env)
    except (ValueError, OSError) as error:
        print(error, file=sys.stderr)
        return 2

if __name__ == "__main__":
    sys.exit(main())
