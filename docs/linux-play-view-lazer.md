# Original osu!lazer in Linux Play View

> This page records initial video-only qualification. Later mixed-audio, native-fence and installed reuse evidence is in [managed Play View](linux-play-view-session.md) and [current status](current-status.md).

The installed Flatpak Gamescope extension can launch a fresh, unmodified
extraction of the user's osu!lazer AppImage inside the windowed hybrid GPU
backend. This is an offline startup/first-run UI qualification, not a
ranked-client, gameplay, input-latency or audio synchronization result.

Reproduce after building the experimental Vulkan-enabled OBS receiver:

    adapters/linux-display/qualify_lazer.sh /path/to/osulazer.AppImage

The harness requires an active X11 desktop, the installed 26.08 Flatpak
runtime and Gamescope extension, the tested Radeon/NVIDIA configuration,
unsquashfs and PulseAudio-compatible PipeWire. It refuses an existing
osu! process, uses a new isolated profile and null audio sink, unshares
network access, disables the AppBridge capture hooks, and snapshots the
test binaries. No original game profile or live OBS settings are edited.
The original AppImage and extracted framework hashes are checked after
the run. The actual game log supplies the Vulkan GPU identity; the gate
also requires startup completion, unique desktop window identity, visible
changing OBS pixels, correct buffer accounting and clean compositor and
receiver exit. Game exit 124 is the intentional bounded timeout; it is
not evidence of graceful game termination.

## Evidence (Dec 1, 2026, Linux workstation)

- build/play-view-original-lazer.JMrXWY: initial actual game run,
  393/404 visible OBS frames, 253 changes, 394 received/1 dropped,
  393 submitted and returned, 392 published, no rejected/removed
  buffers, both receiver and compositor exit 0. Original hashes match.
- build/play-view-original-lazer.PWOH91/report.json: repeatable gate PASS,
  actual NVIDIA Vulkan game, AMD Radeon Gamescope, NVIDIA OBS,
  1280x720 at nominal 144 Hz. 396/407 visible OBS frames, 218 changes,
  398 received/5 dropped, 393 submitted/published/returned,
  zero rejected/removed. Both processes exit 0; game timeout 124,
  original hashes and window identity pass. BASS initialized, but
  audio samples and A/V alignment were not tested.
- Gamescope reports XWayland socket retry, swapchain warnings and
  broken Wayland pipe on exit. These do not prevent the observed
  startup/video qualification, but should not be ignored in longer
  gameplay/reconnect tests.

Native Gamescope is absent on this host; this restricted Flatpak
qualification is not a general-purpose native launcher. Next qualify
real offline gameplay with physical input, mixed audio capture and
latency under matched OBS-off/on conditions. No game injection or
modified official-client assemblies are needed for this video path.
