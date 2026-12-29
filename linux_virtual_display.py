#!/usr/bin/env python3
"""Experimental headless Gamescope/PipeWire qualification; no live OBS changes."""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import time

ROOT = Path(__file__).resolve().parent
WIDTH, HEIGHT, REFRESH = 1280, 720, 144

# Executed by the real game-side XWayland client in the sandbox. Verify
# geometry and refresh independently of Gamescope's command line.
DISPLAY_PROBE = r'''
import ctypes as c
import os
import sys
x = c.CDLL("libX11.so.6")
r = c.CDLL("libXrandr.so.2")
x.XOpenDisplay.argtypes = [c.c_char_p]
x.XOpenDisplay.restype = c.c_void_p
d = x.XOpenDisplay(None)
if not d:
    sys.exit("No X display")
x.XDefaultScreen.argtypes = [c.c_void_p]
x.XDefaultScreen.restype = c.c_int
s = x.XDefaultScreen(d)
for name in ("XDisplayWidth", "XDisplayHeight"):
    f = getattr(x, name)
    f.argtypes = [c.c_void_p, c.c_int]
    f.restype = c.c_int
x.XRootWindow.argtypes = [c.c_void_p, c.c_int]
x.XRootWindow.restype = c.c_ulong
r.XRRGetScreenInfo.argtypes = [c.c_void_p, c.c_ulong]
r.XRRGetScreenInfo.restype = c.c_void_p
r.XRRConfigCurrentRate.argtypes = [c.c_void_p]
r.XRRConfigCurrentRate.restype = c.c_short
conf = r.XRRGetScreenInfo(d, x.XRootWindow(d, s))
mode = (x.XDisplayWidth(d, s), x.XDisplayHeight(d, s),
        r.XRRConfigCurrentRate(conf) if conf else 0)
print("APPBRIDGE_DISPLAY_MODE", *mode, flush=True)
if mode != (1280, 720, 144):
    sys.exit("Unexpected virtual mode")
r.XRRFreeScreenConfigInfo.argtypes = [c.c_void_p]
r.XRRFreeScreenConfigInfo(conf)
x.XCloseDisplay.argtypes = [c.c_void_p]
x.XCloseDisplay(d)
os.execv(sys.argv[1], [sys.argv[1], "--width", "1280", "--height", "720", "--c", "2400"])
'''


def node_serial(info):
    """Use a live serial, not a recyclable PipeWire node ID."""
    properties = {}
    for key, value in re.findall(r'^\s*(?:\*\s*)?([\w.-]+) = "([^"]*)"\s*$', info, re.M):
        if key in properties:
            raise ValueError("Ambiguous PipeWire node properties")
        properties[key] = value
    serial = properties.get("object.serial", "")
    if (properties.get("media.class") != "Video/Source"
            or properties.get("media.name") != "gamescope"
            or properties.get("node.name") not in ("gamescope", "gamescope-brokey")
            or not re.fullmatch(r"[1-9][0-9]*", serial)):
        raise ValueError("Not a verified Gamescope video node")
    return serial


def evaluate(producer, consumer, buffers, dmabufs, width, height, expected):
    stream_pass = (consumer == 0 and buffers == expected == dmabufs
                   and (width, height) == (WIDTH, HEIGHT))
    return {"stream_pass": stream_pass, "lifecycle_pass": producer == 0,
            "pass": stream_pass and producer == 0}


def consume(serial, expected, Gst, Allocators):
    # Reject system memory instead of falling back to CPU copies.
    pipe = Gst.parse_launch(
        f"pipewiresrc target-object={serial} num-buffers={expected} "
        "! video/x-raw(memory:DMABuf) ! fakesink name=probe signal-handoffs=true sync=false"
    )
    result = {"buffers": 0, "dmabufs": 0, "width": 0, "height": 0, "format": "",
              "caps_changed": False}
    first = None

    def handoff(_sink, buffer, pad):
        nonlocal first
        result["buffers"] += 1
        if buffer.n_memory() and all(
                Allocators.is_dmabuf_memory(buffer.peek_memory(i))
                for i in range(buffer.n_memory())):
            result["dmabufs"] += 1
        caps = pad.get_current_caps()
        if not caps:
            result["caps_changed"] = True
            return
        s = caps.get_structure(0)
        mode = (s.get_value("width"), s.get_value("height"), s.get_value("format"))
        if first is None:
            first = mode
            result["width"], result["height"], result["format"] = mode
        elif mode != first:
            result["caps_changed"] = True

    pipe.get_by_name("probe").connect("handoff", handoff)
    try:
        pipe.set_state(Gst.State.PLAYING)
        message = pipe.get_bus().timed_pop_filtered(
            12 * Gst.SECOND, Gst.MessageType.ERROR | Gst.MessageType.EOS)
        if not message:
            result["error"] = "Consumer timeout"
        elif message.type == Gst.MessageType.ERROR:
            error, debug = message.parse_error()
            result["error"] = f"{error}: {debug}"
        elif result["caps_changed"]:
            result["error"] = "Unexpected caps change"
    finally:
        pipe.set_state(Gst.State.NULL)
    return (1 if "error" in result else 0), result


def qualify(branch, expected):
    import gi
    gi.require_version("Gst", "1.0")
    gi.require_version("GstAllocators", "1.0")
    from gi.repository import Gst, GstAllocators
    Gst.init(None)
    for tool in ("flatpak", "vkcube", "pw-cli", "timeout"):
        if not shutil.which(tool):
            raise RuntimeError(f"Missing dependency: {tool}")
    if not re.fullmatch(r"[0-9]+\.[0-9]+", branch):
        raise ValueError("Invalid Flatpak runtime branch")
    build = ROOT / "build"
    build.mkdir(exist_ok=True)
    directory = Path(tempfile.mkdtemp(prefix="linux-virtual-display.", dir=build))
    print(f"EVIDENCE={directory}", flush=True)
    shutil.copy2(shutil.which("vkcube"), directory / "vkcube")
    (directory / "probe.py").write_text(DISPLAY_PROBE)
    log_path = directory / "producer.log"
    command = [
        "timeout", "-k", "3", "35", "flatpak", "run", "--device=dri",
        "--filesystem=xdg-run/pipewire-0", f"--filesystem={directory}:ro",
        "--unset-env=LD_PRELOAD", "--unset-env=VK_INSTANCE_LAYERS",
        "--unset-env=VK_ADD_LAYER_PATH", "--unset-env=VK_LAYER_PATH",
        "--unset-env=OBS_VKCAPTURE", "--unset-env=APPBRIDGE_CAPTURE_SOCKET",
        "--env=DISABLE_OBS_VKCAPTURE=1",
        "--command=sh", f"org.freedesktop.Platform//{branch}", "-c",
        'exec /usr/lib/extensions/vulkan/gamescope/bin/gamescope '
        '--backend headless -w 1280 -h 720 -W 1280 -H 720 -r 144 '
        '-- python3 "$1/probe.py" "$1/vkcube"',
        "compositor", str(directory),
    ]
    result = {"branch": branch, "expected_buffers": expected}
    consumer_status = 1
    stats = {"buffers": 0, "dmabufs": 0, "width": 0, "height": 0}
    with log_path.open("wb") as log:
        producer = subprocess.Popen(command, stdout=log, stderr=subprocess.STDOUT)
        try:
            deadline = time.monotonic() + 12
            while time.monotonic() < deadline:
                output = log_path.read_text(errors="replace")
                match = re.search(r"stream available on node ID: ([0-9]+)", output)
                if match:
                    break
                if producer.poll() is not None:
                    raise RuntimeError("Compositor exited before publishing video node")
                time.sleep(.1)
            else:
                raise RuntimeError("Timed out discovering compositor video node")
            info = subprocess.run(["pw-cli", "info", match[1]], check=True,
                                  capture_output=True, text=True, timeout=4).stdout
            (directory / "node.txt").write_text(info)
            serial = node_serial(info)
            if producer.poll() is not None:
                raise RuntimeError("Compositor disappeared before connection")
            result["node_serial"] = serial
            consumer_status, stats = consume(serial, expected, Gst, GstAllocators)
        except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as error:
            result["error"] = str(error)
        finally:
            # The outer timeout bounds the entire isolated Flatpak lifecycle.
            producer_status = producer.wait()
    output = log_path.read_text(errors="replace")
    mode_pass = bool(re.search(r"^APPBRIDGE_DISPLAY_MODE 1280 720 144$", output, re.M))
    result.update(stats)
    result.update(evaluate(producer_status, consumer_status, stats["buffers"],
                           stats["dmabufs"], stats["width"], stats["height"], expected))
    result.update(producer_exit=producer_status, consumer_exit=consumer_status,
                  mode_pass=mode_pass, no_game_capture_layer=True)
    result["pass"] = result["pass"] and mode_pass
    (directory / "report.json").write_text(json.dumps(result, indent=2) + "\n")
    print(json.dumps(result, indent=2))
    return 0 if result["pass"] else 1


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--branch", default="26.08")
    parser.add_argument("--buffers", type=int, default=120, choices=range(1, 241), metavar="1..240")
    args = parser.parse_args()
    raise SystemExit(qualify(args.branch, args.buffers))
