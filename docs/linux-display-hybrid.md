# Hybrid virtual-display qualification (Linux workstation)

> This is historical synthetic evidence. Later actual game, cached launch and native-fence trials are summarized in [current status](current-status.md).

**Experimental, host-specific runtime gate passed twice.** This is a
headless synthetic Vulkan workload, not an interactive game/Play View
qualification. No installation or global GPU, display, driver, or OBS
profile changes.

## Reproduce

Build the Linux display diagnostic including the Vulkan conversion
backend (see adapters/linux-display/README.md). From an active X11
session on this dual-GPU machine:

    python3 adapters/linux-display/qualify_hybrid.py

The fixture snapshots the locally built receiver and module into a fresh
private build directory. It selects Radeon RAPHAEL (PCI 1002:164e) for
Gamescope, restricts EGL vendor selection to Mesa inside the sandbox,
and selects vkcube GPU index 1. The index is not assumed to be portable:
the gate verifies the actual game GPU is NVIDIA, and that OBS's Vulkan
device matches it by reported name (the native converter itself matches
its OBS GL device UUID). Override the compositor PCI ID, Flatpak branch,
or fixture GPU index explicitly where appropriate. No game capture
injection is used. The gate requires the nominal 6.94 ms swapchain
refresh cycle, 1280x720 changing nonblack OBS output, zero rejected or
removed producer buffers, consistent submission/return accounting,
and clean producer and receiver exits. It does not measure achieved
game frame cadence, physical scanout or latency.

## Evidence, Dec 1 2026

- build/vulkan-conversion-independent.dBVBy3: synthetic converter
  independently rerun on NVIDIA RTX 2070 SUPER, exact RGB parity at
  1280x720 and 37x19 (padded pitch), exit 0.
- build/gamescope-shutdown.HKNyAm/gdb.log: GDB on Gamescope crash PID
  102720, with matching Flatpak executable and runtime libraries
  reconstructed for symbolization. Crash thread unresolved, another
  thread in NVIDIA eglcore free/munmap during process shutdown,
  PipeWire thread polling. This is evidence of driver activity, not
  a definitive root-cause attribution.
- build/gamescope-amd-shutdown.5bnL3k: Radeon-only Vulkan ICD, both
  compositor and vkcube use Radeon, 500 frames, exit 0.
- build/gamescope-nvidia-mesa-egl.MAYB0e: forcing only NVIDIA Vulkan
  ICD with Mesa EGL, vkCreateInstance -9/assertion, exit 134.
- build/gamescope-nvidia-egl-only.zMbsE7: Mesa EGL, both Vulkan ICDs
  available; requested NVIDIA preference but actual compositor AMD,
  Vulkan child NVIDIA; 500 frames, exit 0. A requested GPU is not
  sufficient evidence of actual selection.
- build/gamescope-hybrid-obs.ZwaPfA: explicitly selected AMD
  compositor and NVIDIA child; NVIDIA OBS; 392/412 nonblack,
  337 changes, 844 received/92 dropped/752 submitted/751 published/
  752 early returns, no rejects or removals; both exits 0.
- build/gamescope-hybrid-qualified.45i_ro35/report.json: repeatable
  harness, 392/405 nonblack, 389 changes, 943 received/30 dropped/
  913 submitted/912 published/913 early returns, no rejects or
  removals; both exits 0, every gate true.

## Interpretation

The all-NVIDIA Gamescope shutdown failure remains unresolved. This
separate AMD compositor route avoids it on the present dual-GPU host
while the game and OBS continue to render on NVIDIA. Cross-device
DMA-BUF delivery and conversion succeeded with actual OBS output.
The driver may use system-memory-backed allocations or PCIe transfers
internally; no zero-copy, zero-overhead, or latency guarantee follows.
There is no automatic backend switch. A single-GPU NVIDIA configuration
still needs its own clean-shutdown qualification.

Next: qualify the SDL/nested interactive presentation path, actual
input and real unmodified game with OBS off/on, compare matched GPU
frame pacing and mixed A/V timing, and inspect capture-induced overhead
with representative encoder load before recommending a GPU assignment.
