# Actual VKMS scanout qualification in an isolated guest

2026-12-03, Linux workstation. The goal is to test a real OS-visible
virtual connector without loading a driver into the running
desktop. The host's installed kernel is 7.0.0-44-generic,
with signed VKMS module and CONFIG_DRM_VKMS=m. The public matching
Ubuntu package linux-image-7.0.0-44-generic version
7.0.0-44.44~24.04.1 was downloaded and extracted locally; no apt
installation, privileged read of the installed kernel or host
driver load. KVM is accessible to the current user.

Reproduction using the readable matching kernel image and
compressed VKMS module:

    scripts/qualify-vkms-guest.sh /path/to/vmlinuz /path/to/vkms.ko.zst

Dependencies: QEMU/KVM, busybox (static), C compiler, static libdrm,
pkg-config, zstd, cpio, gzip. The runner builds a tiny RAM-only
guest without virtual display adapter, guest storage, network or
device passthrough. All insmod, modeset and rmmod operations occur
inside the guest. Two independent guest boots validate the positive
and identical-frame negative controls. Evidence stays in build.

The diagnostic checks the driver's exact identity, connected
virtual connector, advertised 1280x720@60 mode, compatible CRTC,
two XRGB8888 dumb framebuffers, three A/B/A modesets and CRTC
readback. Four monotonic CRC entries per step, stable repeated
samples, distinct pattern B, restored pattern A. Disable scanout
and verify mode invalidated; release buffers, close device, remove
module, verify device node gone. The negative control uses two
identical patterns and must reject the result without treating it
as a driver crash or accepting a frozen output. CRC comparisons
establish distinct and repeatable output, not exact per-pixel
values or hardware scanout.

Evidence:
- build/vkms-guest.pO4PfH: initial guest enumerated card0-Virtual-1
  and Writeback-1, modeset succeeded, CRC gate initially failed.
  Corrected actual debugfs path /sys/kernel/debug/dri/vkms/crtc-0/crc,
  hexadecimal frame counters, direct record reads and close-based
  CRC retirement (writing "none" is not required).
- build/vkms-qualification.jAExdC: matching kernel/module hashes in
  inputs.sha256. Both guests boot actual kernel 7.0.0-44-generic
  and report no DRM card before module load. Positive Virtual-1,
  connector52/crtc44, 1280x720@60, scanout checksums e1465b03,
  065ea694, e1465b03. Identical control all e1465b03 and explicit
  rejection. Both disable and retire the guest DRM device, then
  power down. PASS marker and positive/identical logs.
  No host VKMS load; host monitors unchanged (DP-2 and HDMI-0).
  OBS remains running; no frontend installation in this turn.

References: Linux VKMS documentation
https://www.kernel.org/doc/html/latest/gpu/vkms.html
and DRM CRC ABI source
https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/drm_debugfs_crc.c

## Remaining real desktop integration

VKMS is software KMS, not the qualified Gamescope DMA-BUF path.
The guest is a real kernel test, but does NOT qualify an additional
monitor in the host's running Cinnamon desktop, accelerated
rendering on that output, writeback pixel transport, OBS capture
or gameplay timing. Current Xorg RandR reports only NVIDIA-0
provider (Source Output), two active physical monitors; Muffin
DisplayConfig introspection exposes monitor configuration but
not virtual-output creation. No EVDI device/driver. The installed
NVIDIA documentation describes ConnectedMonitor/CustomEDID as
X config options rather than an established runtime add-monitor
API. Do not force disconnected outputs or change Xorg on the live
desktop. The next gate is a controlled compositor/driver test
that exposes a usable desktop monitor and qualifies its capture
transport separately. The verified nested X11/Wayland path
remains the low-risk current alternative.

## Writeback pixel qualification (follow-up)

The same isolated guest now enables the actual DRM atomic and
writeback connector client capabilities, selects a connector
compatible with the active CRTC, and verifies its advertised
XRGB8888 format. The destination is a separate poisoned dumb
buffer. Each nonblocking atomic writeback sets WRITEBACK_FB_ID
and WRITEBACK_OUT_FENCE_PTR, waits up to two seconds for completion
and compares every RGB pixel with the independent expected
pattern; the unused X byte is not asserted. Each capture also
compares against a deliberately wrong expected pattern. The
writeback connector is detached between captures and before
disabling scanout. This is CPU-readable diagnostic output from
software VKMS, not a production zero-copy or GPU path.

Evidence build/vkms-qualification.1AfcCK and repeat with strict
runner gates build/vkms-qualification.rpyakw: connector46, three
921600-pixel captures per guest, zero RGB mismatches in every
capture, 921600 mismatches against the wrong pattern each time.
A/B/A CRC sequence and pixel gate pass; identical-frame guest
matches its expected identical pixels but fails the distinct-frame
gate by design. Both guests retire the DRM device cleanly.
Runner requires all three exact pixel-result lines in both
boots, the positive writeback marker and no positive marker
in the identical control. 155 Python tests and native discovery
CTest pass. No host driver load, desktop modifications or
deployment. Existing OBS remains running.

Remaining: a usable output in the actual desktop compositor,
compositor-authorized capture ownership, continuous frame delivery
and OBS integration. The atomic writeback transaction requires
DRM modesetting authority; it cannot simply be performed by an
OBS plugin against a desktop-owned connector. No claim that
VKMS is the best low-latency backend. Prioritize a supported
desktop virtual-output mechanism or a controlled driver test
before further standalone guest diagnostics.
