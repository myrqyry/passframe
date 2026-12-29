# Hybrid GPU qualification preflight

2026-12-02, Linux workstation: the timing baseline and 80 ms delay challenge
failed before capture began, at libobs X11 EGL initialization
(EGL_BAD_ACCESS). NVIDIA NVML failed with driver/library mismatch,
exit 18. Loaded module 615.71.09, new library 620.73.04; kernel
NVRM log explicitly confirms the mismatch. Mint Update was actively
installing the 620 driver and DKMS was building its module. The
package database was locked by the updater, so its intermediate
configuration status was not proof of an installation failure.

Do not interrupt the package operation or reboot until it completes
successfully and the target boot kernel has a matching installed
module. No driver or package changes were made by this project.

The host-specific NVIDIA hybrid benchmark and timing runner now
require a successful, bounded nvidia-smi query matching
/sys/module/nvidia/version before allocating the private audio sink,
snapshotting fixture binaries, or launching a GPU workload. They
retain gpu-preflight.json on success and failure. This is a necessary
driver health check, not a guarantee that EGL, Vulkan, or NVENC
initialization will succeed. Missing tools, timeout, malformed output
or version disagreement fail closed.

Evidence:
- build/display-timing-0.hhecYH and build/display-timing-80.bjI5DW:
  original failed EGL startup, no output markers, no valid timing pair.
- build/display-benchmark-capture.e8at1q and
  build/display-timing-80.JrTHyt: corrected preflight detects the
  actual NVML mismatch before launching a fixture; both exit 1.
- No change to the repaired PipeWire configuration: 48 kHz,
  default/minimum 1024, maximum 2048, forced quantum disabled.

## Next timing investigation

The last working recording (build/display-benchmark-record.qO3KKO)
shows source-to-OBS video marker timestamp differences ranging
25.586–89.510 ms, whereas nominal generated-audio-to-OBS differences
are 3.930 ms throughout. This identifies video timing variability
as the larger contributor in that fixture; neither timestamp
difference proves physical scanout or speaker latency. Upstream
Gamescope reference code sets SPA_META_Header pts to -1, but the
installed fork's actual metadata has not been qualified. Do not
invent a compositor presentation timestamp from arrival time.

After the driver update and reboot, verify matching driver versions,
OBS EGL/Vulkan initialization, installed Flatpak GL extension,
and the unchanged PipeWire graph. Repeat the 0/80 ms timing pair.
Trace received frame sequence, metadata PTS availability, GPU copy
completion, texture publication, and OBS render timestamp using
an isolated diagnostic build. Preserve the existing strict gates.
