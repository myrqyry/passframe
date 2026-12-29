# Linux virtual display — qualification checkpoint

> This page records the original failed all-NVIDIA qualification, not the current hybrid status. The later hybrid adapter is installed on the test host; see [current status](current-status.md).

Status: experimental, **full gate failed**. Not an OBS source or a production
launcher yet. The objective is an app-visible monitor, a low-latency independent
play view, and a local GPU-native OBS path that never blocks on OBS. A nested
Gamescope monitor is visible to clients launched inside it, not a new
system-wide XRandR output. Preserve the existing compatibility capture mode.

## Reproduction

From the repository root, on a host with Python GI (Gst and GstAllocators),
GStreamer PipeWire plugin, Flatpak, vkcube, pw-cli, and the installed matching
Freedesktop runtime and Gamescope VulkanLayer extension:

    /usr/bin/python3 linux_virtual_display.py

The fixture uses a headless compositor (no physical screen reconfiguration),
checks X11 geometry/refresh from inside the nested XWayland display, runs
vkcube with AppBridge capture injection explicitly disabled, checks the
compositor's own PipeWire Video/Source node identity and serial, requires
DMA-BUF caps, inspects every delivered GstMemory for DMA-BUF type, and
requires a clean compositor exit. It does not launch a personal game or
modify OBS profiles. The temporary video node uses the host PipeWire
server; no persistent graph settings are changed. Reports and logs are
retained in a new private build/linux-virtual-display.* directory per run.
A stream pass does not waive lifecycle failure. No texture contents,
physical scanout/input latency, GPU import into OBS, or overhead claim
follows from the PipeWire buffer type check alone.

## Observed on Linux workstation, 2026-12-01

Linux Mint 22.3, X11, RTX 2070 SUPER (615.71.09), NVIDIA DRM modesetting
enabled. Gamescope is not available in configured APT sources. Existing
Flatpak Freedesktop Platform 26.08 and Gamescope extension commit
38d3f7e4b336427bd98d51a97d8764b9aac012b08e020c2deac8179d9206bb90
(gamescope-brokey 3.17.0) used without installing software.

| Evidence directory | Observation |
| --- | --- |
| build/virtual-display-probe.rX1UTB | Child XRandR 1280x720 at 144 Hz; no PipeWire permission; NVVM compute pipeline failure; exit 139 |
| build/virtual-display-capture.TbZLlu | Vulkan child inside nested monitor, private AppBridge capture layer; real libobs imported 320x240 DMA-BUF, 286 nonblack frames and 285 changes; receiver exit 0, compositor exit 139 |
| build/virtual-display-stream.OKIsVz | No AppBridge injection, compositor PipeWire node, GStreamer negotiated 1280x720 BGRx DMA-BUF and reached EOS after 120 requested buffers; compositor exit 139 |
| build/linux-virtual-display.wjnapukb | Actual automated probe: mode pass, 120/120 buffers with DMA-BUF memory, consumer exit 0, compositor exit 139; stream pass, full gate FAIL |

The repeated producer failure occurred at or after primary child shutdown.
Only the first trial explicitly logged NVVM compilation failure; do not
assume the other crashes have the identical cause. No game modification,
global driver change, or live OBS configuration change was performed.
No Play View or direct compositor-node OBS source is installed.

## Next qualification

* Investigate the shutdown fault with a matched upstream/alternate driver
  or controlled build, retaining the NVIDIA result; no global driver
  replacement as a speculative fix.
* Add a native PipeWire video consumer that negotiates real supported DRM
  formats/modifiers, retains producer buffers through GPU completion,
  uses bounded nonblocking presentation and fails visibly on unsupported
  imports. Qualify actual OBS pixels and clean reconnect/teardown.
* Independently test the interactive view, real input routing and
  frame pacing with OBS off/on; both current physical outputs are ~60 Hz.
  A virtual 144 Hz mode does not imply 144 Hz physical scanout.
* A system-wide selectable output on this X11/NVIDIA host is a separate
  backend investigation. NVIDIA ConnectedMonitor/CustomEDID can require
  a new X session; do not alter active Xorg configuration or invent a
  GPU-connected monitor using only XRandR logical geometry.
* Keep original mixed application audio and real output timing
  qualification; no client modification or independent stems required.
