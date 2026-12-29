# Play View OBS attachment (experimental)

The managed launcher publishes a bounded endpoint record
(video object serial, random private audio sink name, optional third
line exactly `native-fence`) in the current
user's private XDG runtime directory, appbridge-play-view/endpoint.
The legacy two-line form selects polling. The third line requests native
EGL completion hints; unknown modes and extra lines are rejected.
It holds an exclusive advisory lease while the session is live.
Discovery refuses unlocked/stale records, malformed identities,
wrong ownership/permissions and symlinks. It does not wait for the
launcher. The exact serial and private sink remain separately
validated by the capture modules. This is local same-user discovery,
not an authentication boundary against another process of that user.
The launcher withdraws the record before normal cleanup; an abrupt
termination releases the lease but can leave orphaned modules.

Build the independent frontend module:

    cmake -S adapters/play-view-obs -B build/play-view-obs -DCMAKE_BUILD_TYPE=Release
    cmake --build build/play-view-obs -j2
    ctest --test-dir build/play-view-obs --output-on-failure

The frontend adds Tools > Attach AppBridge Play View, which explicitly
adds both video and audio to the selected scene. Both required source
types must be registered. Repeated attachment to the same scene is
idempotent; conflicts leave existing sources unchanged. Source names
are scoped to a session; a new session requires another attachment.
Closed-session items remain in the scene, black and silent in the
observed runs; remove them manually. The explicit Attach or Refresh Managed Play View action supports
reuse of a retired managed pair (see [reuse](linux-play-view-reuse.md)).
The legacy pair has no background reconnect. Conflicting synchronization settings are refused. OBS monitoring is
disabled for the new audio item because the launcher handles
physical playback separately.

## Opt-in persistent video source and live dock

The current source-built display module registers **AppBridge
Persistent Display** (video only). Add it to a scene once, with normal
OBS filters and transforms. It follows the current same-user private
Play View lease without creating a new OBS source. No launch occurs
automatically. When the lease is withdrawn, the video source goes
black; a new verified session binds to the same source. Legacy explicit
video/audio attachment remains available and is not silently migrated.
Do not attach both capture video inputs unless you intend two receivers.
For persistent mixed audio as well, add **AppBridge Persistent Channel
(A/V)** instead of the video-only source. Its public OBS source retains
filters, volume, mute and mixer routing; its private PipeWire input
follows the verified session sink, with no independent mixer tracks.
The current PipeWire audio output capture module must be installed.
Do not also attach the legacy audio/video pair for the same channel.
No default-device fallback is selected. Audio receiving/waiting/provider
availability is reported separately from video health.

The capture supervisor checks the private lease at 200 ms intervals;
it drains the old worker and fences outside OBS graphics ownership,
then starts a new worker for the validated serial. The source UUID and
scoped GPU visitor context remain stable; frame sequence is carried
across sessions. The existing single-transaction display graphics path
is unchanged; no off-lock performance improvement is claimed.

The matching frontend dock reports routine attach outcomes inline (Tools calls also
log feedback). Destructive retirement still asks for confirmation.
It can list and launch existing saved direct-capture CLI profiles,
validating them through the CLI immediately before requesting launch.
This is a direct-capture launch, not a nested-display launch; the
existing nested executable/arguments controls are separate.

The visible dock reads display health from the source's
`appbridge_display_health_v1` local procedure: state, fence mode,
publication count, drops, rejects and fallback count. Counters are
per capture epoch; no physical sync or buffer health inference. Hidden
dock health reads stop. Multiple visible sources are explicitly
ambiguous. The older display module and Mutter backend may not provide
this telemetry.

Qualification: `scripts/qualify-persistent-display.sh` exercises a
current built display module, real GPU Gamescope sessions, original
PipeWire audio, actual dock controls, live health, one stable video
source/filter/item, changing frames after two different session
serials, retirement to black, and both controllers' cleanup. The
Wayland run passed on Linux workstation NVIDIA with the original installed
audio provider and unchanged default sink. Native fixture, not ranked
gameplay; no installed binary or live OBS profile changes.

The December 12 A/V qualification (`APPBRIDGE_TEST_CHANNEL=1`) passed two real
nested Wayland sessions, with only the persistent channel supplying
video and audio. First session 181 visible frames, 159 changes, 152
audible blocks; second 121 visible, 102 changes, 110 audible, zero
invalid audio blocks. Public mute silenced the mix and unmute restored
it; volume and mixer mask, source UUID, scene item and filter survived
rebinding. Both controllers cleaned up and the default sink was
unchanged. The installed PipeWire module logged target-not-found and
unknown-resource errors at retirement; subsequent capture worked.
This does not certify exact A/V synchronization, all hardware, full
frontend restart or glitch-free retirement. The first fixture with
two simultaneous video receivers had no visible frames; use one
capture path per channel. The December 15 hash check matched the retained
hardware receipt against the built display/probe and installed audio
provider, but did not rerun the two-session test. See [current status](current-status.md#december-12-persistent-channel-and-december-15-local-verification).

## Historical runtime qualification (initial attachment)

2026-12-02, Linux workstation, NVIDIA 620.73.04 and restored PipeWire
quantum 1024-2048, force zero. In isolated libobs, attach-test uses
the exact same discovery and scene attachment functions as frontend.
No manually supplied serial/sink. Original unmodified offline
lazer with fresh profile and private audio. All three trials pass
attachment, duplicate/conflict checks, active media and retirement.

- build/play-session.sghlcgbx: actual installed PipeWire audio
  binary, uninstrumented Vulkan diagnostic module.
  453/465 visible frames, 258 changes, 372 audible blocks;
  119 post-retirement frames black and zero audible blocks.
  PipeWire target-not-found/unknown-resource errors on sink
  disappearance; double-destroy warnings at isolated OBS shutdown.
- build/play-session.jlklwu_3: private .deps audio binary avoids
  those PipeWire reconnect errors; 451/462 visible, 248 changes,
  373 audible blocks. Retirement black/silent, but shutdown
  warnings persist when public fixture scenes are not removed.
- build/play-session.r0rmppe8: private .deps audio binary and
  explicit removal of test scene items and public fixture scenes
  before draining OBS destruction work. 454/467 visible frames,
  254 changes, 373 audible blocks, zero invalid audio;
  841 input buffers, 9 dropped, 832 submitted/published/returned,
  no rejected/removed buffers. 119 retired frames all black,
  no audible blocks. Clean source destruction, no double-destroy
  or PipeWire reconnect errors. Original hashes match, launcher
  cleanup passed, endpoint retired. See attach.log and endpoint.json.
  No residual game/compositor or private sink.

Actual frontend module compiled; shared helper is runtime-tested,
not yet clicked in the live GUI. Current installed PipeWire audio
binary differs from the clean private one. The Vulkan adapter
source is still separate in-progress work. Do not install either
experimental component or replace the installed audio plugin without
review/qualification of the exact deployment artifacts. No changes
to live OBS scene collections, audio settings or installation.

## Current deployment

The d17b3c2 frontend/display pair is installed on Linux workstation. The
private attach/reuse receivers exercise the same helper functions
with the actual game and installed video module, including switching
from native notification to polling while preserving outer placement.
See [deployment](linux-play-view-deployment.md) and
[launcher evidence](linux-play-view-session.md). Earlier GUI startup
qualification does not certify the newest full GUI startup. The native
hint is optional; no automatic audio sync or ranked compatibility.
