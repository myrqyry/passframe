# Compositor-native virtual monitor qualification

> The early sections preserve historical experiments; later sections document the managed source and dock. See [current status](current-status.md) for the current deployment boundary.

GNOME Shell 46.0/Mutter 14, Linux workstation, 2026-12-03.
A separate headless GNOME session with a private D-Bus session
and separate HOME/config/cache/data/runtime creates an initial
800x600 monitor. A persistent ScreenCast connection calls
CreateSession, RecordVirtual and Start; negotiation creates a
second 1280x720@60 remote monitor. The fixture is a separate GTK
Wayland client that enumerates both outputs and fullscreens on
the second. Stop removes the second monitor while retaining the
first. No methods are invoked on the user's Cinnamon compositor.
The isolated compositor uses the host PipeWire server, so this
is not a security sandbox or a completely separate media graph.

Reproduce from the repository:
    scripts/qualify-mutter-virtual.sh cpu
    scripts/qualify-mutter-virtual.sh dmabuf

Dependencies: GNOME Shell with headless/virtual-monitor support,
GIO/GStreamer/GstAllocators/GTK3 Python GI, local PipeWire tools,
dbus-run-session; native probe additionally uses a C++17 compiler
and libpipewire-0.3 development files. The probe verifies fresh
serial and producer properties before connecting. Native receiver
requests only advertised BGRx modifiers with variable 0/1 nominal
framerate and max 60/1, DMA-BUF data types only, no CPU mapping
or fallback. It validates FD, buffer type and nonempty chunk,
immediately returns each buffer, and stops after 100 valid
deliveries (bounded diagnostic). It is not an EGL/OBS importer,
and immediate return is safe only because it does not read pixels.

Evidence:
- build/mutter-headless.Y4JJF4: compositor-native Meta-0 with
  native renderer; separate session terminated.
- build/mutter-capture.n38D0O: RecordMonitor CPU trial received
  59 frames, 55 changes; failed required 120-frame gate.
- build/mutter-virtual.CjurwJ: fixed 60/1 nominal framerate
  negotiation failed ("no more input formats").
- build/mutter-virtual.387yBW: corrected variable-rate negotiation,
  100 CPU-readable frames, 97 changes, all four expected fixture
  center colors; second monitor retired.
- build/mutter-dmabuf.U6FVFU: GStreamer DMA-BUF-only caps failed
  negotiation despite advertised NVIDIA modifiers. No fallback
  reclassified as a success.
- build/mutter-qualification.u00MOw: native PipeWire DMA-BUF
  receiver negotiated modifier 216172782120099856, 100 valid
  deliveries, zero invalid, no CPU mapping. Meta-1 creation
  and retirement verified, initial monitor retained. No GPU
  texture import or pixel verification in this run.
- CPU repeat evidence recorded in build/mutter-cpu-final.log:
  100 frames, 97 changes, four expected fixture colors; pass.

The next OBS integration needs negotiated NVIDIA modifier import
and a fenced lifetime contract, rather than widening the existing
Gamescope-only linear modifier assertion. CPU color qualification
and DMA-BUF delivery are separate experiments, not proof of
DMA-BUF pixel correctness, frame timing, or zero overhead.
The current live Cinnamon X11 desktop does not expose Mutter
ScreenCast RecordVirtual; switching compositor is not implicit
authorization. Neither driver nor live display config changed.
Existing OBS still running; newer nested display dock remains
built and not deployed. The native probe and scripts are diagnostic
only and do not install a production backend.

## Native libobs GPU pixel qualification

Run scripts/qualify-mutter-virtual.sh obs or obs-static.
The isolated libobs diagnostic opens the host X11 EGL graphics
context (without loading user scenes); intersects the compositor
BGRx modifier list with the actual OBS XRGB8888 importer list;
requests only explicit DMA-BUF modifiers. Imports the single
plane with its advertised offset and pitch. Draws opaque into an
independent texture render target, holds one producer buffer
through the GL completion fence, and swaps the completed texture
into the diagnostic OBS source. Drops arrivals while a copy is
outstanding rather than increasing queued work. No CPU mapping
of producer buffers. Raw OBS BGRA output at 320x180 is sampled
only for qualification, not a proposed production readback path.
Producer uses the implicit synchronization contract of the
tested PipeWire/Mutter combination; other versions or devices
are not covered.

Initial trial build/mutter-qualification.4PhZY6: 100 published,
2 dropped, 95 recognized color changes, all four expected colors,
0 invalid buffers; receiver nevertheless exited 1. GDB repeat
build/mutter-qualification.WXLZ0s confirmed normal exit code 1,
not a crash. Root cause: stream destruction emits null Format and
clears the live negotiated flag before the final return expression.
Snapshot completed-trial result before destroying the stream,
still reject errors during retirement. The repeat explicitly
reports negotiated=0 after teardown; do not mistake retirement
for failed capture or bypass the completed-trial gate.

Actual positive build/mutter-qualification.YAxKBP: 100 published,
3 dropped, 97 changes, color mask 15, 304 raw callbacks, zero
invalid, receiver exit 0, second monitor retired.
Final repeat build/mutter-qualification.x9RGba: 100 published,
2 dropped, 95 changes, all four fixture colors, 303 raw callbacks,
zero invalid; clean exit and monitor retirement.
Static fixture negative control build/mutter-qualification.0zUOdg:
311 published, 3 dropped, color mask 1, zero recognized changes,
951 raw callbacks, zero invalid; receiver exit 1 as required.
Second monitor retired, negative gate accepted rejection rather
than reporting a capture pass. Plain native DMA-BUF receiver
repeat build/mutter-qualification.noWJF0: 100 valid, zero invalid,
retirement and clean exit. All trials negotiated NVIDIA modifier
216172782120099856. Initial monitor retained with unchanged mode.
155 Python tests and native discovery CTest pass.

This is actual GPU texture import and color qualification through
an isolated libobs renderer, not an installed OBS module, full
pixel identity, physical latency, gaming performance, or a
third monitor in the current Cinnamon session. The diagnostic
source is not registered in the user's running OBS. No desktop
changes or installation. Next extract the verified import/lease
mechanism into an independently built production source and
connect it to a compositor-owned session, with supported-session
detection and explicit opt-in. Preserve the existing Gamescope
adapter and its unrelated in-progress changes.

## Native OBS source with compositor-session ownership

The separate experimental module in adapters/mutter now registers
appbridge_mutter_virtual_display (AppBridge Mutter Virtual Monitor).
It stays inactive on source creation and scene restore; explicit
Create virtual monitor / Retire virtual monitor property buttons
request the worker's lifecycle. The worker opens a private D-Bus
connection, resolves the actual ScreenCast service owner without
activating it, creates one session, requests RecordVirtual and
receives the exact PipeWire node from that session's signal. It
verifies the node's serial and producer identity, requests explicit
OBS-supported modifiers, and holds at most one producer lease until
the GPU copy fence completes. Output is an independent texture,
with no producer CPU mapping. Stop, source destruction and
failure retire owned resources; loss of the node is not a reason
to reconnect to a different one. No persisted capture target.
The format is intentionally limited to 1280x720, nominal maximum
60 Hz, SDR BGRx and implicit producer synchronization. Start/stop
buttons are asynchronous; status currently appears in OBS logs.
There is no automatic scene-load monitor creation or dock linkage.

Build:
    cmake -S adapters/mutter -B build/mutter-source -DCMAKE_BUILD_TYPE=Release
    cmake --build build/mutter-source -j2
    scripts/qualify-mutter-source.sh stop
    scripts/qualify-mutter-source.sh destroy

The actual module is loaded by isolated libobs and exercised via
the registered source property callbacks, not a diagnostic source
substitute. The test starts idle and black, creates the additional
monitor, launches a separate fullscreen GTK client, verifies all
four rendered colors and at least 30 changes, then retires the
monitor. Stop test additionally verifies black output and width
zero before source removal. Destruction test removes a still-live
source. The parent confirms the original display configuration is
identical after retirement.

Final evidence:
- build/mutter-source.uVdppR: explicit start/stop, 41 GPU frames
  published, zero rejected/dropped, 120 raw callbacks, 108 visible,
  all four colors and 30 changes, stopped black, clean source and
  session destruction. Meta-0 unchanged.
- build/mutter-source.cL9fEw: active source destruction, 35 published,
  zero rejected/dropped, 117 raw callbacks, 105 visible, four colors
  and 30 changes, owned monitor removed. Meta-0 unchanged.
- build/mutter-source-unsupported-final.log: private bus without
  Mutter service, start fails closed, no source width or capture.
- build/mutter-source-missing-module.log: missing module failure
  now shuts down libobs and exits 1 instead of crashing in the
  diagnostic harness.
- 155 Python tests and native discovery CTest pass. Source module
  SHA256 475d2d3500b750fda533318e806968c181917e58ea04f74920c8ea3efe37ef33.

These tests establish source callbacks, GPU rendering and owned
session retirement on an isolated Mutter compositor, not the
live Cinnamon desktop. Actual GUI property clicks, repeated
start/stop of the same source, compositor failure, long-running
performance, physical latency, audio and dock integration remain
unqualified. No install: live OBS is running and Cinnamon does
not expose RecordVirtual. Existing capture modules and unrelated
Gamescope converter changes remain untouched.

## Reusable lifecycle and dock control contract

Per-instance procedures monitor_start(), monitor_stop(), and
monitor_status(out string state, out string error) use the same
explicit lifecycle as the source properties. State is idle,
starting, active (completed GPU frame), stopping, or failed.
The last worker error is available without reading logs.
Start while a worker is running is a no-op; repeat starts after
retirement reset negotiation, registry and frame accounting.
No persistent autostart. A first-frame deadline bounds startup
after stream connection; later compositor/node loss clears
output and does not reconnect. The private bus connection also
watches the resolved compositor service owner for disappearance
or replacement. Intentional stream teardown does not turn
normal removal callbacks into a capture failure.

Tests: scripts/qualify-mutter-source.sh repeat and lost.
- Red build/mutter-status-red.log: missing status procedure.
  Green build/mutter-status-green.log: idle then failed on a
  private bus with no Mutter service, no captured output.
- build/mutter-source.T0ZXgc: same source, two explicit starts
  and stops, duplicate start request each cycle, 35 GPU textures
  published per cycle, zero drops/rejections, all four colors
  and 30 recognized changes per cycle, black after each stop.
- build/mutter-source.4bWOz7: repeated test with first cycle
  property callbacks, second cycle monitor_start/monitor_stop
  procedures; duplicate requests use procedure. 35 and 33
  textures published, zero rejects, all four colors and 30
  changes each; original monitor configuration restored between
  cycles and after final retirement.
- build/mutter-source.6XKS6W: terminate only the test-owned
  headless compositor after active color qualification; target
  node removal detected, 35 GPU textures published before loss,
  zero rejected, status failed and width zero, raw OBS output
  black, clean receiver exit and compositor service gone.
  Session Stop reports UnknownMethod because the compositor
  has already destroyed the session; this warning is retained.
- 155 Python regression tests and discovery CTest pass.

The procedures are qualified through real libobs calls; no dock
UI wiring or installation in this checkpoint. Tests do not prove
live GNOME Wayland GUI integration or game latency, and the
current Cinnamon session remains unsupported. The controlled
loss case uses SIGTERM, not an abrupt GPU failure. No live OBS
or desktop configuration changed.

## Unified AppBridge Display dock

Docks > AppBridge Display now exposes explicit backend selection:
Nested display (X11 / Wayland), or Desktop virtual monitor (Mutter).
The existing nested launcher and attach/refresh path remain intact.
For Mutter, the dock polls D-Bus NameHasOwner asynchronously
(without activating the service) and checks source registration.
Presence of the service is a prerequisite, not a guarantee of
RecordVirtual support. The source validates the actual session on
explicit start. No backend is silently substituted. The native
monitor is video-only; audio remains a separate source.

Create/start attaches a tagged managed source to the current scene
before requesting its worker. Attach-only does not start capture.
An existing tagged source is reused, including after renaming.
An untagged source with the reserved name or multiple tagged
sources is a conflict; the dock does not adopt or modify them.
The same managed source can explicitly be added to another scene;
retirement affects every scene referencing it. Status and last
error are queried through the per-source procedure. Stop prompts
the user before requesting retirement. Backend selection does
not stop an active session. OBS shutdown requests retirement of
the tagged monitor and the dock's own nested launcher only.

Evidence build/mutter-source.cuQkVD: actual source module through
the shared dock controller helper: collision refusal, repeated
attach, renamed source lookup, 2 activation cycles, 36/35
published GPU textures, zero rejected or dropped, all four
colors and 30 recognized changes per cycle, black after both
stops, original monitor configuration restored. Source and scene
retire cleanly. The test invokes the actual control procedures;
it is not an automated Qt button click.

Evidence build/unified-dock-gui.2wchdE: isolated OBS startup loads
both candidate modules plus the existing installed Gamescope and
PipeWire audio modules, completes startup with no dock registration
warning. Exact hashes in modules.sha256. 155 Python regressions
and native discovery CTest pass. Actual dock GUI button interaction,
saved scene reload, and a live GNOME desktop remain unqualified.
Current Cinnamon session has no Mutter ScreenCast service.
Existing live OBS is open: neither candidate installed, no live
profile or display changes. No push.

## Actual dock-widget interaction qualification

The unified dock checkpoint is 31d0d84. The subsequent isolated
full OBS accessibility attempt (build/dock-accessibility.STTXGI)
did not expose an accessible OBS app during its bounded startup;
unrelated system plugins and portal initialization delayed startup.
Do not count this as a full frontend interaction pass.

The focused dock-test instead instantiates the actual production
DisplayDock in Qt offscreen, with a test current-scene provider,
real libobs, the built Mutter source module, host NVIDIA graphics
and the separate headless compositor/bus. No mocked monitor or
capture stream. QTest clicks Attach twice, confirms one idle
managed source, clicks Create, checks live status/disablement,
verifies rendered scene colors, switches backend without stopping
the monitor, then clicks Retire and confirms its actual modal
dialog. Verifies idle controls, zero source width and black raw
output with ongoing callbacks; the parent verifies restoration
of the original monitor state and clean process exit.

Reproduce:
    cmake --build build/play-view-obs -j2
    scripts/qualify-mutter-source.sh dock

Evidence build/mutter-source.RzcqmY and stricter repeat
build/mutter-source.mSC8Pu: 37/38 published GPU textures, zero
rejected/dropped, all four colors, 30 recognized changes, 104/101
visible raw callbacks, monitor retired. build/dock-unsupported.log
uses a private bus without ScreenCast: all native monitor buttons
disabled, nested backend remains selectable and start enabled.
155 Python tests and discovery CTest pass.

The Qt Test dependency is used for the harness. This is actual
widget interaction, not full OBS window/menu automation, native
Wayland OBS graphics-context qualification, scene reload or
nested launcher button qualification. Live OBS is still open;
neither new binary installed. Host disk space is low (3.5 GiB
available); no unrelated cleanup or live profile changes.

## Managed source scene persistence

The real dock-widget test now saves a libobs scene collection
to JSON while the managed Mutter source is active, after
renaming the source and setting the scene item position
to (23,37). It explicitly retires capture, destroys the
original scene/source and drains the destruction queue,
then reloads the JSON via obs_load_sources. The managed
source's UUID, name, private ownership tag and placement
are preserved. Restored width is zero and status idle;
after 1.5 seconds the actual dock is still idle, and clicking
Attach reuses the same scene item without starting capture.
The runner requires exactly one owned-stream creation across
the save/load cycle and the original compositor configuration
after exit. No live scene collection is read or modified.

Evidence build/mutter-source.QoT0tV and stricter repeat
build/mutter-source.ialieU: 38/39 published GPU textures,
zero rejected, 0/1 dropped, all four colors and 30 changes,
black after stop, SCENE_RELOAD_IDLE_PASS. Saved JSON remains
in each scratch evidence directory. 155 Python tests and
discovery CTest pass. This establishes the libobs serialization
roundtrip, not full OBS frontend profile switching or a second
explicit capture after reload. Live OBS remains running;
candidate deployment still deferred.

## Local deployment, 2026-12-03

After explicit authorization to close OBS, dismissed the existing
Missing Files modal using its window close action and closed the
main OBS window normally. OBS exited before installation. Backed
up the old frontend under
~/.local/state/appbridge/unified-display-install.6UbAVj and staged
only the new frontend and Mutter source. Verified installed SHA256
frontend 5af793e6f9894511dbc3b4b5d8adbe2ab71a762744b7b624356f7009bf07d386
and Mutter 43be69ee59ccdccd598c3aa7357049e825f89f6f93223f0375662e1fd4f2950f.
Existing Gamescope and PipeWire audio module hashes unchanged.
Restarted normal OBS --verbose; actual startup completed and both
installed modules loaded with no dock registration warning.
Live Cinnamon monitor configuration unchanged. No live monitor
creation or scene attachment attempted. Native Mutter backend
requires a compatible compositor; nested display remains available.
