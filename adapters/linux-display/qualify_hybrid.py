#!/usr/bin/env python3
"""Host-specific, opt-in hybrid-GPU qualification. Never changes desktop settings."""
import argparse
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

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
from linux_virtual_display import node_serial


def assess(producer, obs, producer_exit, obs_exit, *, game_devices=None):
    compositor = re.findall(r"selecting physical device '([^']+)'", producer)
    game = re.findall(r"Selected GPU \d+: ([^\r\n]+?), type: DiscreteGpu", producer)
    if game_devices is not None:
        game = list(game_devices)
    renderer = re.findall(r"Vulkan matched OBS GPU: ([^\r\n]+)", obs)
    cycles = re.findall(r"Swapchain received new refresh cycle: ([\d.]+)ms", producer)
    video = re.findall(r"DISPLAY_OBS frames=(\d+) nonblack=(\d+) changes=(\d+) source=(\d+)x(\d+)", obs)
    leases = re.findall(r"stats received=(\d+) dropped=(\d+) rejected=(\d+) submitted=(\d+) published=(\d+) removed=(\d+) early_returned=(\d+)", obs)
    result = {"producer_exit": producer_exit, "obs_exit": obs_exit,
              "compositor": compositor, "game": game, "renderer": renderer}
    result["gpu_pass"] = (len(compositor) == len(game) == len(renderer) == 1
                          and compositor[0].startswith("AMD ")
                          and game[0].startswith("NVIDIA ")
                          and game == renderer
                          and (game_devices is not None or len(re.findall(r"Selected GPU \d+:", producer)) == 1))
    result["mode_pass"] = bool(cycles) and all(6.8 <= float(c) <= 7.1 for c in cycles)
    result["pixel_pass"] = False
    result["lease_pass"] = False
    if len(video) == 1:
        frames, nonblack, changes, width, height = map(int, video[0])
        result.update(frames=frames, nonblack=nonblack, changes=changes,
                      width=width, height=height)
        result["pixel_pass"] = (width, height) == (1280, 720) and frames >= nonblack > 120 and nonblack >= changes > 30
    if len(leases) == 1:
        received, dropped, rejected, submitted, published, removed, returned = map(int, leases[0])
        result.update(received=received, dropped=dropped, rejected=rejected,
                      submitted=submitted, published=published, removed=removed,
                      early_returned=returned)
        result["lease_pass"] = (submitted > 0 and published > 0
                                and submitted - published in (0, 1)
                                and rejected == removed == 0
                                and returned == submitted
                                and received == dropped + rejected + submitted)
    result["pass"] = (producer_exit == obs_exit == 0 and result["gpu_pass"]
                      and result["mode_pass"] and result["pixel_pass"]
                      and result["lease_pass"])
    return result


def run(args):
    if not os.environ.get("DISPLAY") or not os.environ.get("XDG_RUNTIME_DIR"):
        raise RuntimeError("Run from an active X11 desktop with PipeWire")
    if not re.fullmatch(r"\d+\.\d+", args.branch):
        raise ValueError("Invalid Flatpak runtime branch")
    if not re.fullmatch(r"[0-9a-fA-F]{4}:[0-9a-fA-F]{4}", args.compositor):
        raise ValueError("Invalid compositor PCI vendor:device")
    build = ROOT / "build"
    build.mkdir(exist_ok=True)
    directory = Path(tempfile.mkdtemp(prefix="gamescope-hybrid-qualified.", dir=build))
    print(f"EVIDENCE={directory}", flush=True)
    binaries = ROOT / "build/linux-display-obs"
    for source in (Path(shutil.which("vkcube") or "/nonexistent"),
                   binaries / "display-obs-test", binaries / "appbridge-virtual-display.so"):
        shutil.copy2(source, directory / source.name)
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    command = [
        "timeout", "-k", "3", "26", "flatpak", "run", "--device=dri",
        "--filesystem=xdg-run/pipewire-0", f"--filesystem={directory}:ro",
        "--unset-env=LD_PRELOAD", "--unset-env=VK_INSTANCE_LAYERS",
        "--unset-env=VK_ADD_LAYER_PATH", "--unset-env=VK_LAYER_PATH",
        "--unset-env=OBS_VKCAPTURE", "--unset-env=APPBRIDGE_CAPTURE_SOCKET",
        "--unset-env=VK_DRIVER_FILES", "--unset-env=VK_ICD_FILENAMES",
        "--env=DISABLE_OBS_VKCAPTURE=1",
        "--env=__EGL_VENDOR_LIBRARY_FILENAMES=/usr/lib/x86_64-linux-gnu/GL/glvnd/egl_vendor.d/50_mesa.json",
        "--command=sh", f"org.freedesktop.Platform//{args.branch}", "-c",
        'exec /usr/lib/extensions/vulkan/gamescope/bin/gamescope --backend headless --prefer-vk-device "$2" -w 1280 -h 720 -W 1280 -H 720 -r 144 -- "$1/vkcube" --width 1280 --height 720 --gpu_number "$3" --c 2100',
        "compositor", str(directory), args.compositor, str(args.game_index),
    ]
    obs_exit = 125
    producer_log = directory / "producer.log"
    obs_log = directory / "obs.log"
    error = None
    with producer_log.open("wb") as output:
        producer = subprocess.Popen(command, stdout=output, stderr=subprocess.STDOUT)
        try:
            deadline = time.monotonic() + 12
            while time.monotonic() < deadline:
                log = producer_log.read_text(errors="replace")
                match = re.search(r"stream available on node ID: (\d+)", log)
                if match:
                    break
                if producer.poll() is not None:
                    raise RuntimeError("Compositor exited before node appeared")
                time.sleep(.1)
            else:
                raise RuntimeError("No compositor video node")
            info = subprocess.run(["pw-cli", "info", match[1]], check=True,
                                  text=True, capture_output=True, timeout=4).stdout
            (directory / "node.txt").write_text(info)
            serial = node_serial(info)
            if producer.poll() is not None:
                raise RuntimeError("Compositor disconnected before OBS launch")
            with obs_log.open("wb") as receiver:
                obs_exit = subprocess.run(
                    ["timeout", "-k", "3", "14", str(directory / "display-obs-test"),
                     str(directory / "appbridge-virtual-display.so"), str(serial), "--probe-vulkan"],
                    stdout=receiver, stderr=subprocess.STDOUT, timeout=19,
                ).returncode
        except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as exc:
            error = str(exc)
        finally:
            producer_exit = producer.wait()
    result = assess(producer_log.read_text(errors="replace"),
                    obs_log.read_text(errors="replace") if obs_log.exists() else "",
                    producer_exit, obs_exit)
    if error:
        result.update(error=error)
        result["pass"] = False
    (directory / "report.json").write_text(json.dumps(result, indent=2) + "\n")
    print(json.dumps(result, indent=2))
    return 0 if result["pass"] else 1


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--branch", default="26.08")
    parser.add_argument("--compositor", default="1002:164e")
    parser.add_argument("--game-index", type=int, choices=range(32), default=1)
    raise SystemExit(run(parser.parse_args()))
