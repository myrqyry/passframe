# Managed Play View launcher (experimental)

On Linux workstation, use the existing appbridge command:

    appbridge play --appimage ~/Desktop/osulazer.AppImage --monitor default
    # Optional experimental EGL notification path:
    appbridge play --appimage ~/Desktop/osulazer.AppImage --monitor default --native-fence

A separate window runs the original extracted osu!lazer, offline,
using the installed Flatpak Gamescope extension, Radeon compositor,
NVIDIA game renderer, 1280x720 and requested 144 Hz in both focus
states. No original game profile or executable is modified.
The launcher owns its verified cached extraction and writes a persistent
separate offline profile under ~/.local/share/appbridge/play-view/profile
unless --fresh is supplied. Import maps into that separate client
manually. No network or ranked play is provided. Close the game or
Ctrl+C in the launching terminal to end the session. --seconds N
is available for bounded tests. Without --monitor the private
audio sink is silent to the desktop. --monitor default resolves
the actual default output at launch, or supply an exact Pulse sink.
The loopback requests 60 ms latency and pins both ends; this is
not a measured physical playback latency or an adaptive buffer.

A new private session directory is printed. Its atomically written
endpoint.json reports state, exact new PipeWire video object serial,
private audio sink, monitor route and settings for the experimental
OBS video/audio source types. Only use the endpoint while state is
ready; readiness means the capture endpoint exists, not game
startup success. The two sources must be created with these exact
settings. On the qualification host the matching frontend and video
adapter are installed; select a scene and explicitly use Tools >
Attach or Refresh Managed Play View (or Attach AppBridge Play View for
a separate pair). An isolated receiver can also consume the manifest.
The serial is not stable across sessions; no background auto-attach or
reconnect. See [attachment](linux-play-view-obs.md) and
[deployment](linux-play-view-deployment.md). Session files are retained
for inspection; the application payload is
shared by SHA-256 under $XDG_CACHE_HOME/appbridge/appimages (default
~/.cache/appbridge/appimages). It is mounted read-only in the sandbox,
with separate writable profiles and session imports. Each launch verifies
the source and full extracted-tree digests. New entries are published by
atomic rename after extraction. Corrupt entries fail closed. At most two
version entries or interrupted staging directories are admitted; no
automatic eviction because an orphaned sandbox might still use them.
Retire unused cache entries explicitly only after verifying all sessions
are closed. Existing session evidence is not automatically deleted.

## Actual qualification (2026-12-02)

build/play-session.u6zaddej, --fresh --seconds 30 --monitor default.
NVIDIA 620.73.04 preflight passed; private video serial 833, private
sink appbridge_play_view_8ccb47230658452e, verified both module-loopback
legs to NVIDIA HDMI. Default output unchanged. Isolated receiver using
the already-qualified traced module consumed the published serial/sink:
705 callbacks, 693 visible, 556 changes, 562 audio blocks/560 audible,
zero invalid/reversed audio blocks, overlap 11527 ms; 686 received,
5 dropped, 681 submitted/returned, 680 published, zero rejected/removed,
no trace overflow. The only application stream in the private sink
snapshot was osu!. Both processes exit zero; game timeout 124 by
design. Original AppImage and framework hashes match. State closed,
cleanup errors empty, no remaining session sinks or Gamescope
processes. This verifies startup/menu capture and actual audio routing,
not acoustic playback, gameplay, input latency, physical 144 Hz
scanout, or absolute synchronization. Persistent profile reuse,
manual close, hot unplug and forced termination still require testing.

## Cached launch qualification (2026-12-03)

Actual original AppImage through appbridge play --fresh --seconds 10
and --seconds 12: build/play-session.jtdv6rdn (miss) and
build/play-session.vpqgutyz (hit). Both created actual osu! Vulkan
swapchains and new PipeWire endpoints, producer exit 0, child timeout
124 as requested, original hashes and complete tree digest unchanged,
no cleanup errors. Second game's /proc mountinfo confirms the cache
mount is ro (saved cache-mountinfo.txt). Both retained sessions 42 MiB;
shared extraction 311 MiB. Historical fresh sessions 353–355 MiB.
164 Python tests, 13 native tests. This verifies launch/cache lifecycle,
not gameplay, recorded A/V or startup-speed improvement. No automatic
reaping or byte quota; the two-entry limit is an admission bound.

### Native fence selection

The managed launcher uses GL-fence polling by default.
`--native-fence` requests native EGL completion wakeups;
`--no-native-fence` explicitly selects polling for diagnostics. Polling
remains the automatic runtime fallback. The private endpoint's optional
third line is exactly `native-fence`; old two-line endpoints continue selecting polling. The
new Play View frontend forwards the option to `diagnostic_native_fence`
and records it in managed-source ownership metadata. Reattaching with
conflicting settings is refused. Use matching updated frontend and
virtual-display binaries; older frontends reject the extended endpoint.

Actual isolated original lazer startup/menu qualification (2026-12-03):
`appbridge play --appimage ~/Desktop/osulazer.AppImage --fresh --seconds 25 --native-fence`
with private libobs `attach-test` and the newly built modules. Evidence
`build/play-native-opt-in.4OJdYyYw`, session `build/play-session.x9cwjtkf`.
Both launcher and receiver exit 0; 1320 native events / 1320 submissions
and publications, 5 drops, 0 rejects or fallbacks. Eight-second media
window: 284 visible frames, 221 changes, 156 audible mixed blocks,
0 invalid. Source and audio retire to black/silent, original hashes
unchanged, cleanup errors empty. Not actual gameplay or timing proof.
This initial test used build artifacts; see the later installed checkpoint below.

### Installed opt-in checkpoint

Both matching d17b3c2 binaries installed together while OBS was closed
(2026-12-03); rollback copies and hashes in
`build/play-native-install.F8dn4j5r`. Installed display hash
ed30a3c937aaa34403373ede8aee97b917c53909da3f9c911fab7e0526abfada;
frontend hash 3bd1beb409b6d01c2b19f0a4fa8a984a9cea1c05bb23b0b90bcca03de3d11802.
Both match build artifacts. Installed display isolated load and actual
managed-scene refresh test pass: native session `play-session.vv_1axy7`
-> default polling session `play-session.390am_h1`, same outer item and
position 23,37, media passes on both. 1340 native completions, zero
fallbacks/rejects; second source 646 polling publications, zero rejects.
Both launchers and receiver exit 0; original hashes pass, no cleanup
errors. Frame counts cover different capture durations. The private
receiver exercises the frontend attachment implementation; full OBS
frontend startup and live profiles were not exercised or changed.

### Remaining converter work

The native-fence option changes GL completion wakeups, not Vulkan
submission scheduling. The split converter API is verified in a
standalone GPU fixture, but the capture worker still uses synchronous
conversion. No new async CLI flag or automatic mode promotion exists.
See [current status](current-status.md) and [frame lineage](linux-play-view-frame-lineage.md).
