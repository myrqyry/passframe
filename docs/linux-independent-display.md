# Independent nested display and OBS owner

> Historical initial nested-display checkpoint. Optional host X11 support was added in [native X11 compatibility](linux-nested-x11.md); the matching frontend is now locally installed. See [current status](current-status.md).

2026-12-03, Linux workstation. The host is NVIDIA X11 with physical
HDMI-0 and DP-2. No loaded VKMS/EVDI module. Follow-up found
VKMS on disk (see linux-nested-x11.md for corrected evidence).
No host RandR, Xorg config, DRM driver or physical display
changes were made. This is not an additional desktop monitor.

The independent controller starts the existing qualified
Gamescope hybrid compositor (Radeon, NVIDIA-capable clients),
without osu! or another game, in a 1280x720 nested window
requesting 144 Hz. A private same-user Wayland socket is
exposed through a restricted runtime directory. Native host
Wayland applications can join later and leave independently.
XWayland's socket remains inside Flatpak; arbitrary host X11
apps cannot target this display. Native applications retain
normal host privileges/network access; compositor network is
unshared. No game modifications, no app process injection.
The existing offline osu! launcher remains separate.

Start with appbridge display [--monitor default].
Launch a compatible native Wayland app via:
    appbridge display-run -- vkcube-wayland
Use Ctrl+C to retire the controller. Close or save applications
before stopping the display; a client may hang or fail on
Wayland disconnect. Native host application audio is directed
to the private Pulse sink through PULSE_SINK; applications
that ignore it are not guaranteed to be captured. Default
desktop output is not changed. Monitor option requests 60 ms.

The OBS frontend adds Docks > AppBridge Display with Start,
Stop owned display, Monitor audio and Attach/refresh controls.
Explicit Start uses QProcess and an owner stdin pipe. Closing
that pipe retires the controller; external sessions may be
attached but cannot be stopped by the dock. Existing Tools
menu remains. No autostart or true monitor claim. The nested
display still lives outside the OBS rendering thread.

Actual evidence:
- build/independent-qualification.AFFeYD, independent display
  build/independent-display.whxp9wqm. Native host vkcube-wayland
  selects NVIDIA RTX 2070 SUPER; separately launched paplay
  provides private mixed audio. Installed OBS display/audio
  binaries: 702 callbacks, 690 visible, 641 changes; 561/561
  audible blocks, zero invalid/reversed, 11465 ms overlap.
  686 received, 7 dropped, 679 submitted, 678 published,
  zero rejected. Receiver, audio and compositor exit 0.
  Test client overran the display lifetime and hung after
  disconnect; only this owned diagnostic process was terminated
  (exit 143). Not a claim of arbitrary application retirement.
- build/independent-owner.2ib7g25m. No game; native 120-frame
  Vulkan client exits 0 while the display remains live.
  Owner stdin EOF then clean compositor exit 0, endpoint,
  socket and audio sink removed, original default sink unchanged.
  Stale launch rejected.
- build/independent-dock-gui.B9VxdX: isolated Xvfb GUI startup
  loads candidate frontend and existing capture modules, reaches
  Startup complete without dock registration warning. No actual
  dock button clicked in this isolated GUI; owner pipe path
  independently runtime-tested. User OBS remained running,
  so the updated frontend is built but not yet installed.
  The CLI is live via existing ~/.local/bin/appbridge symlink.

152 Python tests pass plus native discovery CTest. Existing
parallel Vulkan source modifications untouched. No physical
latency, actual 144 Hz scanout, desktop monitor exposure, game
compatibility or zero-overhead claims. A true OS-visible virtual
monitor requires a separately qualified display-driver backend;
do not change the live Xorg configuration merely to simulate it.

## Nested display dock runtime qualification

The real DisplayDock Qt widget now uses the same current-scene
provider for the nested attach action as for Mutter. The focused
nested-dock-test loads the installed video and audio modules
into isolated libobs, clicks Start, Attach (twice), and Stop
with the actual modal confirmations. It launches a separate
native Vulkan application and a 440 Hz tone into the private
display and sink, with physical monitoring disabled. It checks
the managed pair, nonblack/changing output, audible valid
audio, and black/silent output with ongoing callbacks after
retirement. The user scene collection is not accessed.

Reproduce:
    cmake --build build/play-view-obs -j2
    scripts/qualify-nested-dock.sh

Evidence build/nested-dock.zitnMa: original red test failed
because the nested attach path bypassed the injected scene
provider. Controller retired cleanly. Refactor shares the
same attachment logic with the Tools actions.
build/nested-dock.jciHxG: 199 raw frames, 180 visible, 167
changes, 152 audible blocks, zero invalid, GPU 182 published,
one dropped, zero rejected. Stricter repeat
build/nested-dock.BRW96J: 198 raw frames, 180 visible, 167
changes, 152 audible blocks, zero invalid, GPU 181 published,
two dropped, zero rejected. Exact controller identity matched
build/independent-display.kkui3vid, exit 0 and no cleanup
errors. Default audio sink unchanged, global PipeWire clock
unchanged. 155 Python tests and discovery CTest pass.
Actual dock widget qualification, not full OBS-window clicks
or game performance measurement.

## Launch applications from the dock

Start the nested display, then enter or browse to an absolute
executable path (including executable AppImages), optionally
supply arguments, and click Launch application. The separate
X11 launch checkbox is enabled only when X11 compatibility
was selected for the owned display. Arguments use Qt command
splitting, not shell expansion; no shell is implicitly invoked.
The launcher delegates to display-run, which validates the
live private endpoint and applies the display/audio environment
before exec. No host display fallback. The launcher is detached
so the dock does not own or forcibly terminate user applications;
the status says launch requested, not application ready. Close
or save applications before retiring the display. Only a dock-
owned nested session enables the new launcher, not arbitrary
external Play View sessions. No persisted application autostart.

Red: build/nested-launch-red.log (missing launch controls).
Green: build/nested-dock.BxbvHk, actual button launches test-owned
Vulkan fixture, 180 visible frames, 166 changes, 151 audible
blocks, zero rejected/invalid. Final build/nested-dock.lRI7to:
relative executable rejected, real launched fixture confirmed,
180 visible, 161 changes, 149 audible blocks, 172 published
GPU textures, three drops, zero rejected/invalid. Controller
build/independent-display.cbjjjbm4 retired cleanly. Start/attach/
stop and disabled post-stop launcher verified. Mutter widget
and scene reload regression build/mutter-source.Rl0IJH passed
with 39 published textures, zero rejected, one drop. 155 Python
tests and discovery CTest passed. Native X11 CLI was qualified
previously; new X11 launcher control not runtime-qualified.
No game or latency qualification from this fixture.

## X11 dock launcher qualification

scripts/qualify-nested-dock.sh x11 exercises both X11 checkboxes
and the actual launcher button. The fixture verifies its private
DISPLAY and XAUTHORITY, absent WAYLAND_DISPLAY, authorized
xdpyinfo dimensions 1280x720 and rejected unauthenticated
connection before executing glxgears. Tests verify that the
authority is removed during retirement and the exact controller
reports clean exit. Evidence build/nested-dock.idfEvG: 181
visible frames, 174 changes, 140 audible blocks, 185 published
GPU textures, one drop, zero rejected/invalid. Native Wayland
repeat build/nested-dock.O8R7Er: 180 visible, 165 changes,
148 audible blocks, 177 published, two drops, zero rejected/
invalid. Both controller cleanup gates passed. 155 Python tests
and discovery CTest pass. Not gameplay or physical latency proof.
