#!/usr/bin/env python3
"""Independent Gamescope play window, and isolated hybrid-GPU qualification.

The window is owned by Gamescope, not by the OBS render thread. Native
launches run the requested application as-is; the Flatpak test is a
separate, restricted synthetic fixture, not a general application sandbox.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import resource
import shutil
import subprocess
import sys
import tempfile
import time
import uuid

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(Path(__file__).resolve().parent))
from linux_virtual_display import node_serial
from qualify_hybrid import assess

PHASES = ("before", "during", "after")


def native_command(executable, width, height, refresh, output_width, output_height,
                   compositor, app):
    for value, limit in ((width, 7680), (height, 4320), (refresh, 360),
                         (output_width, 7680), (output_height, 4320)):
        if type(value) is not int or not 1 <= value <= limit:
            raise ValueError("Invalid virtual/display geometry or refresh")
    if not executable or not app or not app[0] or app[0].startswith("-"):
        raise ValueError("An explicit game command is required")
    if compositor is not None and not re.fullmatch(r"[0-9a-fA-F]{4}:[0-9a-fA-F]{4}", compositor):
        raise ValueError("Invalid compositor PCI vendor:device")
    command = [executable, "--backend", "sdl", "-w", str(width), "-h", str(height),
               "-W", str(output_width), "-H", str(output_height), "-r", str(refresh)]
    if compositor:
        command += ["--prefer-vk-device", compositor]
    return command + ["--", *app]


def view_gate(phases, capture_pass, window_closed):
    if set(phases) != set(PHASES) or not capture_pass or not window_closed:
        return False
    return all(p["samples"] >= 6 and p["nonblack"] >= 6 and p["changes"] >= 4
               and p["samples"] >= p["nonblack"] >= p["changes"]
               for p in phases.values())


def window_identity(name, classes, app_id):
    return (isinstance(name, str) and name.casefold() == "gamescope"
            and app_id in classes
            and any(c.casefold() in ("gamescope", "gamescope-brokey") for c in classes))


class WindowObserver:
    """Read only the newly created Gamescope client pixmap, never the desktop."""
    def __init__(self, app_id):
        self.app_id = app_id
        from Xlib import display, X, error
        from Xlib.ext import composite
        self.composite = composite
        self.X, self.error = X, error
        self.display = display.Display()
        if not self.display.has_extension("Composite"):
            self.display.close()
            raise RuntimeError("XComposite unavailable")
        self.display.composite_query_version()
        self.root = self.display.screen().root
        self.clients = self.display.intern_atom("_NET_CLIENT_LIST")
        self.before = self.ids()
        self.window = None
        self.redirected = False

    def ids(self):
        prop = self.root.get_full_property(self.clients, self.X.AnyPropertyType)
        return set(prop.value.tolist()) if prop is not None else set()

    def find(self):
        candidates = []
        for wid in self.ids() - self.before:
            window = self.display.create_resource_object("window", wid)
            try:
                name = window.get_wm_name()
                classes = window.get_wm_class() or ()
                if (window_identity(name, classes, self.app_id)
                        and window.get_attributes().map_state == self.X.IsViewable):
                    candidates.append(window)
            except self.error.XError:
                continue
        if len(candidates) > 1:
            raise RuntimeError("Ambiguous newly created Gamescope windows")
        if candidates:
            self.window = candidates[0]
            # The observer owns this automatic redirection request only.
            # The window remains displayed by the X server; production
            # launches never use this diagnostic observer.
            if not self.redirected:
                catch = self.error.CatchError()
                self.window.composite_redirect_window(self.composite.RedirectAutomatic, onerror=catch)
                self.display.sync()
                if catch.get_error() is not None:
                    raise RuntimeError("Cannot redirect diagnostic Play View window")
                self.redirected = True
            return self.window.id
        return None

    def sample(self):
        if self.window is None or self.window.id not in self.ids():
            raise RuntimeError("Play View window disappeared")
        geom = self.window.get_geometry()
        if (geom.width, geom.height) != (1280, 720):
            raise RuntimeError(f"Unexpected Play View size {geom.width}x{geom.height}")
        catch = self.error.CatchError()
        pixmap = self.window.composite_name_window_pixmap(onerror=catch)
        self.display.sync()
        if catch.get_error() is not None:
            raise RuntimeError("Cannot observe compositor-owned Play View pixmap")
        try:
            data = pixmap.get_image(geom.width//2 - 64, geom.height//2 - 36,
                                    128, 72, self.X.ZPixmap, 0x00ffffff)
            raw = data.data
            # The tested X11 TrueColor pixmap is 32 bits per pixel; ignore
            # unused high byte. Readback belongs exclusively to this fixture.
            if len(raw) != 128 * 72 * 4:
                raise RuntimeError("Unsupported fixture pixmap layout")
            pixels = memoryview(raw)
            nonblack = any(pixels[i] > 16 or pixels[i+1] > 16 or pixels[i+2] > 16
                           for i in range(0, len(raw), 4))
            return nonblack, hashlib.sha256(raw).hexdigest()
        finally:
            pixmap.free()

    def close(self):
        # Disconnect also releases any automatic redirection owned by
        # this connection, including if the window disappeared.
        self.display.close()


def observe(observer, duration, process=None):
    stats = {"samples": 0, "nonblack": 0, "changes": 0}
    previous = None
    deadline = time.monotonic() + duration
    while time.monotonic() < deadline:
        if process is not None and process.poll() is not None:
            break
        visible, digest = observer.sample()
        stats["samples"] += 1
        if visible:
            stats["nonblack"] += 1
            stats["changes"] += previous is not None and digest != previous
            previous = digest
        time.sleep(.12)
    return stats


def qualify(args):
    if not os.environ.get("DISPLAY") or not os.environ.get("XDG_RUNTIME_DIR"):
        raise RuntimeError("Run from the active X11 desktop and PipeWire session")
    if not re.fullmatch(r"\d+\.\d+", args.branch):
        raise ValueError("Invalid Flatpak runtime branch")
    if not re.fullmatch(r"[0-9a-fA-F]{4}:[0-9a-fA-F]{4}", args.compositor):
        raise ValueError("Invalid compositor PCI ID")
    build = ROOT / "build"
    build.mkdir(exist_ok=True)
    directory = Path(tempfile.mkdtemp(prefix="play-view-qualified.", dir=build))
    print(f"EVIDENCE={directory}", flush=True)
    for source in (Path(shutil.which("vkcube") or "/nonexistent"),
                   build / "linux-display-obs/display-obs-test",
                   build / "linux-display-obs/appbridge-virtual-display.so"):
        shutil.copy2(source, directory / source.name)
    app_id = "org.appbridge.PlayViewProbe." + uuid.uuid4().hex
    observer = WindowObserver(app_id)
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    game = native_command("/usr/lib/extensions/vulkan/gamescope/bin/gamescope",
                          1280, 720, 144, 1280, 720, args.compositor,
                          [str(directory / "vkcube"), "--width", "1280", "--height", "720",
                           "--gpu_number", str(args.game_index), "--c", "1100"])
    command = ["timeout", "-k", "3", "32", "flatpak", "run", "--socket=x11",
               "--device=dri", "--filesystem=xdg-run/pipewire-0", f"--filesystem={directory}:ro",
               "--unset-env=LD_PRELOAD", "--unset-env=VK_INSTANCE_LAYERS",
               "--unset-env=VK_ADD_LAYER_PATH", "--unset-env=VK_LAYER_PATH",
               "--unset-env=OBS_VKCAPTURE", "--unset-env=APPBRIDGE_CAPTURE_SOCKET",
               "--unset-env=VK_DRIVER_FILES", "--unset-env=VK_ICD_FILENAMES",
               "--env=DISABLE_OBS_VKCAPTURE=1",
               f"--env=SDL_APP_ID={app_id}", f"--env=SDL_VIDEO_X11_WMCLASS={app_id}",
               "--env=__EGL_VENDOR_LIBRARY_FILENAMES=/usr/lib/x86_64-linux-gnu/GL/glvnd/egl_vendor.d/50_mesa.json",
               "--command=sh", f"org.freedesktop.Platform//{args.branch}",
               "-c", 'exec "$@"', "compositor", *game]
    producer_log, obs_log = directory / "producer.log", directory / "obs.log"
    phases = {}
    obs_exit = producer_exit = 125
    window_closed = False
    error = None
    receiver = None
    try:
        with producer_log.open("wb") as output:
            producer = subprocess.Popen(command, stdout=output, stderr=subprocess.STDOUT)
            try:
                deadline = time.monotonic() + 10
                while time.monotonic() < deadline:
                    log = producer_log.read_text(errors="replace")
                    match = re.search(r"stream available on node ID: (\d+)", log)
                    if match and observer.find() and "Selected GPU" in log:
                        break
                    if producer.poll() is not None:
                        raise RuntimeError("Compositor exited before Play View ready")
                    time.sleep(.1)
                else:
                    raise RuntimeError("Play View window or node not ready")
                info = subprocess.run(["pw-cli", "info", match[1]], check=True,
                                      capture_output=True, text=True, timeout=4).stdout
                (directory / "node.txt").write_text(info)
                serial = node_serial(info)
                print(f"PLAY_VIEW_WINDOW={observer.window.id:#x}", flush=True)
                time.sleep(.4)
                phases["before"] = observe(observer, 1.3, producer)
                print("BEFORE", phases["before"], flush=True)
                with obs_log.open("wb") as log:
                    receiver = subprocess.Popen(
                        ["timeout", "-k", "3", "14", str(directory / "display-obs-test"),
                         str(directory / "appbridge-virtual-display.so"), serial, "--probe-vulkan"],
                        stdout=log, stderr=subprocess.STDOUT)
                    # Measure the active window during the independent OBS process.
                    phases["during"] = observe(observer, 6, receiver)
                    obs_exit = receiver.wait(timeout=12)
                print("DURING", phases["during"], flush=True)
                phases["after"] = observe(observer, 1.3, producer)
                print("AFTER", phases["after"], flush=True)
            except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as exc:
                error = str(exc)
            finally:
                if receiver is not None and receiver.poll() is None:
                    receiver.terminate()
                    receiver.wait(timeout=5)
                # Outer timeout bounds the synthetic producer even on failure.
                producer_exit = producer.wait(timeout=36)
                deadline = time.monotonic() + 2
                while observer.window is not None and time.monotonic() < deadline:
                    if observer.window.id not in observer.ids():
                        window_closed = True
                        break
                    time.sleep(.1)
    finally:
        observer.close()
    result = assess(producer_log.read_text(errors="replace"),
                    obs_log.read_text(errors="replace") if obs_log.exists() else "",
                    producer_exit, obs_exit)
    result.update(capture_pass=result["pass"], window_closed=window_closed, phases=phases)
    result["pass"] = view_gate(phases, result["capture_pass"], window_closed) and error is None
    if error:
        result["error"] = error
    (directory / "report.json").write_text(json.dumps(result, indent=2) + "\n")
    print(json.dumps(result, indent=2), flush=True)
    return 0 if result["pass"] else 1


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="action", required=True)
    launch = sub.add_parser("launch", help="Start a native Gamescope Play View")
    launch.add_argument("--width", type=int, default=1280)
    launch.add_argument("--height", type=int, default=720)
    launch.add_argument("--refresh", type=int, default=60)
    launch.add_argument("--output-width", type=int, default=1280)
    launch.add_argument("--output-height", type=int, default=720)
    launch.add_argument("--compositor")
    launch.add_argument("app", nargs=argparse.REMAINDER)
    probe = sub.add_parser("qualify", help="Run the isolated synthetic hybrid fixture")
    probe.add_argument("--branch", default="26.08")
    probe.add_argument("--compositor", default="1002:164e")
    probe.add_argument("--game-index", type=int, choices=range(32), default=1)
    args = parser.parse_args()
    if args.action == "qualify":
        return qualify(args)
    executable = shutil.which("gamescope")
    if not executable:
        parser.error("Native Gamescope is not installed; Flatpak qualification is separate")
    app = args.app[1:] if args.app[:1] == ["--"] else args.app
    command = native_command(executable, args.width, args.height, args.refresh,
                             args.output_width, args.output_height, args.compositor, app)
    env = os.environ.copy()
    env["DISABLE_OBS_VKCAPTURE"] = "1"
    for key in ("OBS_VKCAPTURE", "OBS_VKCAPTURE_NAME", "APPBRIDGE_CAPTURE_SOCKET"):
        env.pop(key, None)
    return subprocess.call(command, env=env)


if __name__ == "__main__":
    raise SystemExit(main())
