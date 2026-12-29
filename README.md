# Passframe (experimental)

Low-overhead application-to-OBS media transport (codebase/CLI: AppBridge), initially Linux/X11. Two complementary paths:
- Compatibility: pinned obs-vkcapture (GL/Vulkan DMA-BUF video) and PipeWire application audio. No game source patch required; the graphics layer still runs inside the game process. Do not assume official ranked-client compatibility.
- Cooperative: native AppBridge PCM Audio OBS source and C ABI producer library for timestamped 44.1/48 kHz interleaved stereo float PCM, one producer per named bus. No desktop capture, extra encoding or playback reroute. This is implemented/tested for audio, including a cooperative ManagedBass DSP adapter, now wired into an isolated experimental source-built framework for lazer (startup/menu and selected isolated replay fixtures; see the revision-specific evidence).

## Primary user-facing direction

AppBridge's rhythm-game goal is to preserve the original relationship between gameplay visuals, music and hitsounds through OBS capture and output. Use the original unmodified clients and their existing mixed application audio. Separate music/effects capture and patched osu! frameworks are not requirements or priorities. The cooperative PCM SDK remains available for applications that intentionally integrate it; isolated cooperative results are research evidence, not the recommended osu! setup.

Prioritize convenient opt-in launch profiles, native GPU capture, mixed-audio capture, source-relative A/V timing through real OBS output, and bounded recovery from buffering or scheduling stalls. Do not infer physical synchronization or ranked-client compatibility from offline test results. No automatic live offset changes without qualified evidence.

## Current Play View (Linux, experimental)

For the installed dual-GPU Linux configuration, the recommended **offline
unmodified osu!lazer** route is the independent Gamescope Play View. The
game's window is separate from OBS; its video is captured via PipeWire
DMA-BUF and its original mixed audio via a private sink. The Radeon
compositor and NVIDIA game/OBS renderer configuration is host-specific,
not a general-purpose display driver.

```sh
# Default: asynchronous Vulkan conversion and GL-fence polling (current source).
appbridge play --appimage /path/to/osulazer.AppImage --monitor default
# Optional: native EGL completion wakeups, with polling fallback.
appbridge play --appimage /path/to/osulazer.AppImage --monitor default --native-fence
```

With the current built display module, you can instead add
**AppBridge Persistent Display** once for automatic video rebinding
between Play View sessions, or **AppBridge Persistent Channel (A/V)**
for persistent mixed audio and video. Do not duplicate the legacy
capture pair in that scene. The matching AppBridge frontend dock provides live display health and
saved direct-capture profile launching. These persistent source types
require the current source-built modules; the older installed pair on
the qualification host does not establish their availability.

For the explicit legacy pair instead, select an OBS scene, then
**Tools > Attach or Refresh Managed Play View**. This explicitly attaches the session's video and mixed audio,
and preserves the managed outer scene item on later session refreshes.
The CLI creates a separate offline profile and verifies a read-only
content-addressed AppImage extraction; use `--fresh` for a disposable
profile. Omit `--monitor` for silent desktop playback. Close the game
or interrupt the launcher to retire its endpoint. The explicit pair requires manual refresh; the opt-in persistent sources
rebind to verified leases without changing their source identity. No
automatic timing correction or ranked-play support is claimed.

The qualification host has the December 7 asynchronous Vulkan display
binary, including scoped GPU frame exchange and delayed native notification
recovery, alongside the earlier matching frontend and PipeWire audio
module. The December 12 persistent-source builds remain uninstalled.
See [deployment and rollback](docs/linux-play-view-deployment.md) for
revision-specific hashes. Native EGL notification is only a wakeup hint;
the GL fence remains authoritative. Real menu capture and synthetic
encoded filter-chain tests passed; stock replay qualification remains open.

See [current status and validation matrix](docs/current-status.md),
[launcher and cache](docs/linux-play-view-session.md),
[OBS attachment](docs/linux-play-view-obs.md),
[deployment and rollback](docs/linux-play-view-deployment.md), and
[GPU frame lineage](docs/linux-play-view-frame-lineage.md).
For native Wayland or authenticated X11 apps, see the separate
[independent display](docs/linux-independent-display.md) and
[X11 compatibility](docs/linux-nested-x11.md) controllers.
The [Mutter backend](docs/linux-mutter-virtual.md) needs a compatible
compositor; [system-display provisioning](docs/linux-nvidia-system-display.md)
and [Windows Zako](docs/zako-vdd.md) remain separate investigations. The NVIDIA system-wide display candidate has offline configuration/EDID and rollback preparation, but still requires local administrator activation and a new graphical session. No third selectable monitor or game-facing capture is claimed yet.

## Experimental remote transport

The optional [Ratcast qualification](docs/ratcast-qualification.md) verifies
encoded audiovisual media between an experimental native OBS receiver
and encoded output over loopback. It is disabled by default; LAN/WAN,
calibrated synchronization, long-duration GPU playback under complex load
and official client interoperability remain unqualified. H.264 NVENC encoding and opt-in
NVDEC decoding passed native OBS loopback tests on RTX 2070 SUPER.
The hardware decoder uses host transfers for OBS publication, not zero-copy.
A separate opt-in CUDA-to-OpenGL probe verifies device-to-device NV12
plane copies, GPU RGBA conversion and a bounded shared-context handoff
through 1080p, including an isolated libobs source-rendering and Synapse texture
publication fixture. The separate opt-in `APPBRIDGE_RATCAST_GPU_SOURCE=ON`
build adds a synchronous NVIDIA GPU loopback receiver (NV12 H.264 only)
with timestamped texture slots and a scoped Synapse visitor; the
ordinary receiver remains independent. The opt-in
`APPBRIDGE_RATCAST_HD_TEST=ON` fixture (with GPU source and NVENC
qualification enabled) passed a 20-second 1080p60 synthetic loopback:
1,134 decoded/published frames, no decoded-frame host transfers or sender
queue drops, and 960 changing frames over 16 steady-state seconds.
Automatic GPU reconnection passed separately at 320x180. These are
same-host qualification results, not a long soak or zero-copy claim. Optional `APPBRIDGE_RATCAST_FRONTEND=ON`
builds a separate sender-controls plugin for Tools → AppBridge Ratcast sender,
with encoder, port, bitrate, audio track and start/stop controls.
An opt-in isolated desktop fixture qualifies the actual OBS menu and
exit lifecycle, including occupied-port startup recovery.
Experimental receiver low-latency mode uses bounded timestamp-ordered
playout queues; it is opt-in and may skip intermediate video frames.
An opt-in loopback-only receiver reconnect setting retries with fresh sessions.
A separate optional sender availability setting supports sequential single-viewer
replacement on a new keyframe.
Local capture remains independent. Ratcast build qualification requires
the explicit root option APPBRIDGE_RATCAST_QUALIFICATION=ON plus the
selected experimental feature options; ordinary root tests do not
exercise the remote transport.

## Build and run
Requires CMake, C++17, libobs SDK, EGL/OpenGL, Vulkan, X11/XCB, PipeWire and SDL2 development libraries. The dependency script builds pinned sources under ignored .deps; it needs no root and does not overwrite an OBS profile.
```sh
scripts/build-deps.sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j2
ctest --test-dir build --output-on-failure
python3 -m unittest discover -s tests -v
# Use the actual executable/launcher for the game, not a guessed installation path.
./appbridge.py launch --backend gl -- /path/to/game
./appbridge.py launch --backend vulkan -- /path/to/game
```
Choose Game Capture in OBS and match the executable; for mixed audio use PipeWire Application Audio Capture. Do not capture the same audio again through desktop audio. For cooperating apps, create AppBridge PCM Audio with a unique bus name; call appbridge_pcm_open() outside the realtime callback, then appbridge_pcm_send() (or appbridge_pcm_send_rate() for 44.1 kHz) with at most 256 stereo frames and the first sample's CLOCK_MONOTONIC timestamp. Retry opening on a non-realtime control thread after disconnect; the cooperative BASS controller already performs bounded reattachment. See include/appbridge/sender.h. A failed send drops the packet; producer must never retry in the realtime callback.

## Tests on Linux workstation (2026-11-30)
OBS SDK 32.0.1, RTX 2070 SUPER, NVIDIA 615.71.09, PipeWire 1.0.5. Isolated libobs receiver, 320x240 60fps, no encoder, temporary silent sink. Actual DMA-BUF import confirmed in receiver logs for GL and Vulkan, no CPU video readback in the transport (raw test output does read back for measurement).
```sh
scripts/test-capture.sh gl
scripts/test-capture.sh vulkan
scripts/test-capture.sh direct
```
GL: 125 red and 141 green frames, 123 audible and 206 quiet PCM blocks; 5 paired onsets, audio minus video +42.814 to +48.147 ms.
Vulkan: 292 nonblack frames, 291 changed frame signatures from vkcube.
Direct PCM: 132 red and 141 green frames, 134 audible and 195 quiet blocks; 5 paired onsets, -8.058 to -0.058 ms.
These are short synthetic output-timestamp observations, not calibrated display-to-ear latency, a game benchmark, or a claim of universal sync. Fixture timestamps are callback generation time, not verified hardware presentation time. Pairing uses nearest onset with a half-second bound; startup excluded. See the follow-up real-client compatibility test below; no actual gameplay timing result yet. Measure repeated runs, frame pacing, audio drift, encoder load and input latency before adopting defaults.

## Limitations
Linux 64-bit and qualified 32-bit OpenGL producer transports. osu!stable on Wine WoW64 uses a 64-bit host producer despite its PE32 game executable; the tested renderer is ANGLE/D3D9 via DXVK/Vulkan; Windows D3D9/GL and WASAPI process loopback are separate future backends. No game binary modification or gameplay input interception. For ranked use, verify official client/capture policy; develop any modified lazer client offline. Direct audio v1/v2 requires an absolute isolated XDG_RUNTIME_DIR owned by the current user (not a symlink, with no group/other access), unique named buses, little-endian hosts, one producer per bus, and source creation before producer open. The PCM receiver holds an exclusive per-bus lock and recovers a stale same-user socket only after a nonblocking probe reports no listening peer; it refuses live/foreign endpoints and keeps the small lock file for safe future ownership; no cross-user/network transport. Timestamp sanity rejects stale/out-of-order/future packets; dropped packets are not recovered. No game-audio scheduling or hardware-clock calibration yet. No direct producer GPU SDK yet.

Renderloom remains the in-OBS optimization consumer. Future integration may expose exact source generation/revision when the transport can certify a completed frame; do not pretend a mutable shared texture is an immutable revision. No hard dependency or change to Renderloom.

## osu! follow-up
The desktop lazer AppImage passed isolated, logged-out GL GPU capture and PipeWire application audio capture. The cooperative BASS tap separately passed dual-stem tests using the AppImage's exact ManagedBass and native BASS versions, including native-rate resampling inside OBS. See [integration evidence and reuse decisions](docs/osu-integration.md) for source revisions, test counts, constraints and the remaining client integration. Run `scripts/test-bass.sh` with the matching cached NuGet packages and .NET 9; `scripts/test-lazer.sh /path/to/osulazer.AppImage gl` requires a free capture socket and no already-running osu! client. It launches an isolated temporary profile and does not modify the original client.

The cooperative framework patch and offline actual-client test are described in [integration evidence](docs/osu-integration.md#source-built-cooperative-client-checkpoint). The source-built framework is opt-in and must not replace a ranked-play installation.

For i386 producers on the supported Debian/Ubuntu amd64 environment with existing 32-bit graphics runtime: `scripts/build-deps32.sh`, then `scripts/test-capture32.sh`. Select `--arch 32` for a known 32-bit native producer, not according to host OBS architecture. The GL test exercises real GPU transport; the Vulkan test only verifies layer loading/instance creation. Current osu!stable passed offline startup/menu GPU and application-audio qualification on Winello Wine 11.12 WoW64; gameplay synchronization remains unqualified.


## Reproducible isolated stable qualification

The ordinary OBS Game Capture source and PipeWire Application Audio Capture form the separate compatibility route. On the tested Winello/WoW64 configuration, enable the client's normal compatibility renderer setting (ANGLE/D3D9 through DXVK); launch a user-configured Wine executable with:

```sh
./appbridge.py launch --backend vulkan --arch 64 --name osu-stable -- /path/to/wine /path/to/osu!.exe
```

Select `osu-stable` in OBS Game Capture and `osu!` in PipeWire Application Audio Capture (the observed Wine application name, not the host binary wine-preloader). No extra desktop audio copy. This is a launch example for an already configured working Wine prefix, not an installer or claim of ranked-client qualification.

For development, build the isolated private endpoint with `scripts/build-private-capture.sh` after the standard dependencies. Its opt-in filesystem socket lets the receiver run on the real NVIDIA desktop while the test game uses a separate offline network namespace and explicitly numbered private display. The standard upstream abstract socket and installed capture plugin are unchanged. `--socket /private/dir/capture.sock` requires the corresponding private 64-bit build and a current-user-owned mode-0700 parent. `scripts/test-capture.sh gl|vulkan|direct` uses that endpoint so normal OBS can stay running.

```sh
fixture=$(scripts/prepare-stable-fixture.sh /path/to/pinned-winello-archives | tail -1)
scripts/test-stable.sh "$fixture"
```

Inputs: the two SHA-256-pinned osu-winello release archives (see script) and the exact official 16-file stable snapshot in `.deps/stable-current`, verified against docs/stable40-20261130-manifest.json. No download or installation occurs in preparation; the fresh test prefix is created under /dev/shm only if sufficient space exists. On this development machine the public archives are preserved in an external archive area (`<windows-drive>/experiments/appbridge-winello-runtime`). A private original test tone/beatmap is included. Neither script touches the original game or login profile. The runner defaults to 22 seconds of startup/menu capture, accepts `APPBRIDGE_TEST_SECONDS=15..120`, and rejects an occupied test display or concurrent test.

Stable capture is mixed audio, not separate hitsounds/music. Subsequent native offline Auto fixtures verified selected gameplay and audio cadences (see below); full recorded A/V and physical presentation timing remain unqualified. The private endpoint is a development adapter, not a second OBS plugin to load alongside the regular module.

## Optional timing and telemetry

The media path does not depend on telemetry. The Linux cooperative framework probe is opt-in, reads no game memory, and publishes a 40-byte AFT1 packet per successful draw/swap cycle on a separate local datagram endpoint (reserved bus name `frame-v1`). It records sequence, draw start, swap entry and swap return on the same monotonic clock domain as the PCM sender. These are CPU boundaries, not GPU completion/scanout. Open the collector before the game; absent collector or library disables the probe, disconnect drops samples without waiting. Reconnect requires restarting this diagnostic session. No automatic A/V correction is applied.

```sh
scripts/prepare-framework-timing.py .deps/src/osu-framework
# Build the exact framework revision as described in docs/osu-integration.md.
scripts/test-framework-timing.sh build/coop-lazer.EXAMPLE /path/to/patched/osu.Framework.dll
python3 telemetry.py beatmap tests/stable-fixture.osu --time-ms 1250
python3 telemetry.py companion --seconds 20
python3 telemetry.py rhythm --seconds 20
```

The framework test reuses only an existing isolated extracted fixture, runs offline on private Xvfb :482, restores its prior framework DLL and writes a small raw trace to build/ plus a percentile report. The raw file is a sequence of little-endian `<IIQQQQ` records; the first 100,000 accepted records are retained at most (4 MB); report percentiles use the latest 100,000 observations per metric and adjacent sequence pairs only. Sequence gaps count between accepted records. The standalone collector is `python3 telemetry.py frames --seconds 25 --raw new-file.aft`; run with a dedicated private XDG_RUNTIME_DIR shared by producer and collector.

The beatmap helper reads complete legacy timing-point records and break events from an explicitly supplied file. It supplies map-time BPM, meter, beat/measure phase, Kiai (effect mask 1, not the omit-first-bar-line flag) and breaks; it is not a full ruleset/legacy parser, does not apply mods/rate or timing offsets, and has not been compared across the complete osu! map corpus. The companion command uses optional installed Python websockets (tested 16.0) and only the local /tokens WebSocket. It subscribes to gameplay tokens, never login or profile tokens, converts seconds to milliseconds, records per-field arrival times, rejects negative or non-integer map IDs, and clears cached fields on map-ID transitions. These sparse, possibly delayed observations are not authoritative game clock samples. No running StreamCompanion instance was used in validation. The `rhythm` receiver accepts optional v1 native ruleset snapshots from the Groove Coaster and Music Diver custom rulesets over `appbridge-rhythm-v1.sock` in a shared private `XDG_RUNTIME_DIR`; see [custom ruleset telemetry](docs/rhythm-telemetry.md).

## A/V calibration and combined qualification

Run `scripts/test-calibration.sh 0` and `scripts/test-calibration.sh 80`, then pass the two reported JSON paths to `python3 calibration.py --compare BASE/report.json DELAYED/report.json`. The isolated SDL fixture generates eight irregular visual/audio pulses, records each actual source onset (CPU swap entry and first above-threshold sample generation time), and correlates them to OBS output timestamps using non-overlapping matching windows. Missing, ambiguous or extraneous events fail qualification rather than being paired to the wrong pulse. The intentional 80 ms delay tests whether the measured output distinguishes source timing from differential transport delay. This is a controlled diagnostic, not a universal OBS sync offset or a physical latency measurement.

`scripts/test-lazer-combined.sh EXISTING_ISOLATED_FIXTURE PATCHED_FRAMEWORK_DLL` runs the actual offline lazer client using its experimental Vulkan renderer, the private GPU capture endpoint, both cooperative PCM buses and frame telemetry concurrently. It uses a dedicated Xvfb :483 and restores the isolated fixture DLL and framework configuration. For the qualified NVIDIA configuration, set `VK_ICD_FILENAMES=/usr/share/vulkan/icd.d/nvidia_icd.json` on invocation. Evidence is written to a unique build subdirectory. This validates coexistence during menu playback; it does not establish frame identity, gameplay timing, or renderer overhead.

### Automated encoded-marker calibration

Run `scripts/calibrate.sh` for the isolated three-run diagnostic (0, 80 and 650 ms injected audio delay). It creates a unique evidence directory and a machine-readable summary, rejects incomplete or ambiguous captures, and does not need a dock or change the active OBS configuration. This is a qualification test of the compatibility GPU + direct PCM path, not automatic live-source calibration.

The fixture now encodes eight explicit event IDs in complementary visual nibbles and independent paired audio frequencies. The receiver samples the visual code and uses a bounded 20 ms frequency analysis window to recover audio identity while retaining threshold-onset time. IDs must match uniquely across both streams; the old timestamp matcher remains available for legacy logs. This controlled signal is not a general QR/chirp decoder, does not operate on arbitrary game audio, and is not intended for broadcasting. All test sounds go to an isolated sink. Automatic correction should be separately qualified against the actual source and encoder-aligned output timeline before applying a delay.

The approaches in Audio Video Sync Dock (norihiro/obs-audio-video-sync-dock, e4ad2941ed5f2982e9f17b76ebaf22096319f3cb) and Klaps (matiaspl/klaps, a8b6c0d51b1484769e3f627ae051d82481296f3d) informed the design. Both repositories report GPL-2.0; no code or assets were copied. Their encoder-aligned output analysis remains a follow-up. No new dock or mandatory plugin dependency.

The automated calibration suite also attaches a private diagnostic encoded output inside the standalone libobs receiver. It uses two fixed-rate metadata-only encoders (60 Hz BGRA and 48 kHz stereo PCM) to decode event identities before OBS interleaves the packets, then evaluates their presentation timestamps after interleaving. No compressed video, audio, network stream, or recording is generated. The report separates raw-clock and interleaved-PTS results. Output PTS is relative to its own origin, so absolute producer-to-output latency is intentionally omitted from the aligned report. Run `APPBRIDGE_ALIGNED_PROBE=1 scripts/test-calibration.sh 80` for an individual test; the full `scripts/calibrate.sh` now enables both timelines by default. This is a fixed-format diagnostic of the isolated fixture, not a hardware encoder measurement or a live source-offset controller.

### Confidence-gated correction qualification

Run `python3 scripts/qualify-correction.py` to test an actual OBS source sync offset in isolated capture processes. This is a diagnostic using an intentional 80 ms source audio delay and an initial 100 ms OBS audio offset. It repeats the baseline twice, proposes a bounded nonnegative offset only for complete, repeatable encoder-aligned measurements, and repeats the proposed setting twice. The policy preserves the source's intended timing rather than forcing every audio/video event to coincide. It accepts only a substantial, repeatable improvement; incomplete events, excessive jitter, unsupported offsets or failed reverification retain the original recommendation. No active OBS scene collection is opened or written. Each temporary receiver exits after its measurement, so the test does not need to undo a live setting.

The synthetic PCM diagnostic now uses a continuous 48 kHz sample clock paced against CLOCK_MONOTONIC rather than treating SDL callback arrival times as sample timestamps. The normal playback fixture remains on SDL. Diagnostic markers describe the scheduled sample timeline; deadline misses or failed PCM delivery fail the run. This does not characterize an application's real DAC clock.

### Recovering from a late diagnostic producer

The clock-paced synthetic PCM producer now skips expired blocks and resumes at the next current sample-block boundary if a scheduling stall exceeds 20 ms. It never replays that backlog or stretches the sample timeline. Recovery is bounded (250 ms per gap, 500 ms total, at most 64 gaps); a failed nonblocking send is also recorded as a discontinuity. Each run reports the exact skipped sample ranges. The calibration rejects any recovery within 250 ms before or 250 ms after either 200 ms marker interval. Safe silence-only gaps can still qualify if every marker and the existing confidence checks pass. Automated calibration and correction can retry a contaminated trial at most twice, preserving its evidence. Direct individual trials remain useful for deliberate fault injection: `APPBRIDGE_TEST_STALL_AT_MS=2000 APPBRIDGE_ALIGNED_PROBE=1 scripts/test-calibration.sh 80` introduces a 75 ms stall between markers; using 3500 instead exercises rejection at a marker. This is a synthetic-producer recovery policy, not a newly qualified game/audio-device recovery algorithm.

### PCM receiver catch-up
The actual AppBridge PCM Audio source now rejects complete packets whose end timestamp is more than 50 ms old. It does not queue stale packets for later playback or change the producer clock. A detected gap greater than 12 ms, discarded stale packet, or sample-rate transition arms a 2 ms raised-cosine fade-in on resumed samples (96 frames at 48 kHz, 88 at 44.1 kHz). The fade spans short packets if necessary and adds no lookahead buffer. Normal samples retain their timestamps and values. These are fixed conservative initial thresholds, not hardware-clock estimates. Recovery counters are emitted when the source worker stops. Run `scripts/test-pcm-recovery.sh` to exercise stale rejection and the fade through actual libobs source capture callbacks using a private endpoint. This policy is receiver-side only; adaptive resampling, OBS internal queue recovery, real gameplay and hardware timing remain unqualified.

### Clock drift and frame freshness

`python3 clock_recovery.py anchors.jsonl` evaluates an explicit sample-position clock trace. Each JSON line supplies `epoch` (new value on seek/restart/clock change), `rate` (44100 or 48000), `frame` (cumulative sample position), `mono_ns` (simultaneously observed monotonic timestamp), and `quality` (`sample_position`, `callback_estimate` or `synthetic`). The sample-position designation is a contract for the producer, not an independently authenticated hardware timestamp. The estimator keeps at most 64 anchors, uses long-baseline median slopes, requires a 30-second span, and rejects excessive drift, residuals or disagreement between subwindows. The candidate ratio is advisory only; callback estimates and synthetic-labelled data cannot enable it. No adaptive resampling is applied to current PCM streams. Test inputs that emulate the sample-position contract validate the math, not a physical device clock.

The live frame collector now reports CPU swap-return-to-receipt age, counts stale telemetry over 50 ms, observes producer stalls over 50 ms between adjacent frames, and tracks the latest fresh timing record separately from historical records. It marks the latest observation noncurrent when its age exceeds 50 ms. This is timing-message freshness, not GPU frame age or a content revision. Raw AFT1 files keep their original 40-byte format; receipt metrics require live observation and cannot be reconstructed from those raw files alone.

### Offline lazer gameplay qualification (all four rulesets)

`VK_ICD_FILENAMES=/usr/share/vulkan/icd.d/nvidia_icd.json scripts/test-lazer-replay.sh build/coop-lazer.oHnm9K .deps/src/osu-framework/osu.Framework/bin/Release/net10.0/osu.Framework.dll` builds a small standalone diagnostic against the exact extracted lazer assemblies, generates an original 20-object map and local replay for the selected ruleset, imports both in memory into a fresh isolated profile, and invokes the game's public replay-player API. It does not automate live gameplay, sign in, or submit scores; the runner uses a private network/display namespace and silent audio sink. The original desktop executable and personal data are not changed. The fixture's patched framework and temporary diagnostic assembly are restored/removed when the runner exits.

The test requires actual successful judgement events, the results screen, and one unambiguous 1700 Hz test hitsound on the OBS effects bus per expected judgement. It also preserves CPU frame timing during gameplay. Audio onset is measured at the raw OBS callback block boundary; it is not sample-accurate latency, a hardware-clock anchor or visual-hit identity. Pass an optional third argument: `standard` (default), `taiko`, `catch`, or `mania`. The report verifies the actual ruleset ID. Fixtures cover standard circles, taiko centre hits, stationary fruit catches and four-key mania single notes. They do not yet cover dense patterns, catch movement/dashes, sliders, rolls, or holds, and are not a capture overhead benchmark. See `docs/osu-integration.md` for results.

### Replay capture cost measurement
Pass a fourth argument of `off` to `scripts/test-lazer-replay.sh` to disable the capture Vulkan layer, cooperative BASS taps and standalone OBS receiver while retaining the same isolated replay and CPU timing instrumentation. The default `on` exercises all capture paths. Run `python3 replay_benchmark.py OFF_EVIDENCE_DIR ON_EVIDENCE_DIR` to compare complete same-ruleset reports with matching beatmap/archive payloads and replay bytes. The comparison rejects missing timing records, incomplete judgements or mismatched gameplay windows. It reports CPU timing-record rate and frame interval percentiles, not display FPS. Use repeated, alternating runs under comparable host load before drawing performance conclusions. The capture-off report does not claim any captured hitsounds.

PCM receiver shutdown diagnostics now break down rejected packets into malformed, timestamp order, future timestamp and nonfinite-sample counts, in addition to stale packets and recovered gaps. The acceptance policy and fade behavior are unchanged.

### Alternating replay benchmark
Run `VK_ICD_FILENAMES=/usr/share/vulkan/icd.d/nvidia_icd.json python3 scripts/benchmark-replays.py build/coop-lazer.oHnm9K .deps/src/osu-framework/osu.Framework/bin/Release/net10.0/osu.Framework.dll --mode catch --pairs 2` for a two-pair AB/BA pilot (off/on, on/off). Select 1–16 pairs explicitly; the runner serializes its own trials, preserves a manifest and every trial's logs, checks binary identity and available disk space, and stops on failure rather than dropping inconvenient observations. Before/after load averages and OBS process presence are recorded, not controlled. No power or equivalence claim is made from the pilot. Pair summaries use the paired runs, not individual frame intervals as independent observations.

Capture-enabled replay reports now include native libobs cumulative render and video-output counter deltas over the interior of the gameplay window (approximately one-second sampling), sampled average rendering time and active output cadence. The receiver has no real streaming or recording encoder; these are compositor and raw video-output measurements, not hardware encoding, network or unique GPU frame measurements.

### Dense replay qualification

The isolated replay runner accepts a fifth argument `dense` (default `basic`). For example, append `mania on dense` after the fixture and framework paths. Dense maps contain four 16-onset bursts at 125 ms spacing, moving Catch fruits, and 16 simultaneous two-note Mania chords (80 Mania judgements). The hitsound detector uses short 35 ms test samples. Mixed chord onset groups are not individual note identities. The strict dense matching gate uses a -45/+75 ms association window; a separate sequence report checks exact burst counts, order, first-onset anchors and held-out timing residuals. It cannot override a failed strict gate. The basic benchmark runner remains unchanged.

### Audio stage diagnostics (isolated dense replay only)

Set `APPBRIDGE_TEST_AUDIO_TRACE=1` for a capture-enabled dense replay using the matching source-built framework and receiver. Rebuild the framework using the pinned preparation script before the test. The diagnostic-only ATT1 suffix carries callback-entry and pre-send monotonic observations in the same datagram; the normal APB1 C ABI and wire format are unchanged. The receiver records accepted packets with receipt time and measures 1700 Hz test-tone onsets before OBS, at the resampled source capture callback and at the raw output callback, using bounded 10 ms windows. It dumps its bounded records after capture, not on the realtime producer callback. Run `python3 audio_stages.py EVIDENCE/game.log EVIDENCE/receiver.log` for the independent stage report. It qualifies complete temporal association of 64 separated onset groups, not physical audio latency or per-note identity. The resampled source callback exposes the pre-placement timestamp, not the internal adjusted audio queue timestamp. Recorded packet counts are accepted packets, not a complete ledger of producer attempts or drops.

For the standalone test receiver only, `APPBRIDGE_TEST_FIXED_BUFFER_MS=64` with tracing enabled uses the public OBS fixed-buffering API. Never apply this setting to live OBS just to run the test. No automatic delay correction or resampling is enabled. Leave both diagnostic variables unset in ordinary use.

The traced standalone receiver also records native OBS buffering increases with monotonic observation timestamps. The stage report reconciles those events against the original OBS log and partitions audio observations into buffering epochs. Its `buffering_guard` distinguishes stable observations, known buffering, mid-measurement changes, unexplained shifts/high observation age, and incomplete evidence. These classifications are advisory; none authorize automatic A/V correction without independent visual timing evidence. Old untimed traces remain useful for stage analysis but cannot qualify the buffering guard.

### Rendered gameplay marker identity

For the isolated dense Standard replay only, set `APPBRIDGE_TEST_VISUAL_TRACE=1 APPBRIDGE_TEST_AUDIO_TRACE=1` and run the existing replay runner with `standard on dense`. An opt-in diagnostic overlay encodes the judgement ID into 16 colored cells (two sentinels, seven bits and their complements). The harness records a draw-node observation and OBS decodes the captured pixels, with a matching 1366x768 compositor base and 320x240 output. Run `python3 visual_sync.py EVIDENCE/game.log EVIDENCE/receiver.log` to qualify ordered visual identity independently of audio and, only if audio stages also qualify, report the source-relative sample-timestamp differential. Draw submission is not GPU completion, and the marker is not proof of immutable full-frame content or physical presentation. No live game overlay or automatic correction is installed.

The BASS adapter bounds estimated capture timestamps to an 80 ms whole-callback end budget relative to callback entry and preserves continuity across up to 40 ms late callback jitter. If generation overruns that budget it deliberately discards the entire callback from capture (not playback), without advancing the last emitted timeline, rather than causing repeated partial packet rejection. The control thread reports skipped frame counts. This is a bounded loss mitigation, not lossless catch-up or hardware-clock resampling.

### Stable basic gameplay capture
The isolated stable Wine fixture has now completed a native offline Auto gameplay run with 20 perfect circle judgements and 20 captured mixed-audio test tones. See docs/osu-integration.md for exact evidence and the native menu workflow. Set APPBRIDGE_TEST_STABLE_REPLAY=1 only in the standalone capture test to collect mixed 1700 Hz marker onsets; analyze a 20-note, one-second-spacing fixture with `python3 stable_audio_evidence.py RECEIVER_LOG`. External replay import, separate stable stems and individual A/V identity are not yet qualified. No gameplay input automation is required; the original client's unranked Auto mod renders and plays the map.

### Repeatable stable Auto gameplay test

Run `APPBRIDGE_STABLE_EVIDENCE_ROOT=/path/to/portable/evidence scripts/test-stable-auto.sh ISOLATED_WINELLO_DIRECTORY dense` (use `basic` for the original 20-note schedule). The runner uses the original fixture generator and an MP3-backed, content-addressed stable beatmap in the isolated test prefix, a private Xvfb display/network namespace, and a dedicated audio sink. It waits for explicit confirmation of the selected synthetic song: inspect the private screenshot and record the confirmed map identity and fixture equivalence in `selection-confirmed.json`, then create `start-auto.confirmed` in the run evidence directory. Only a single native Auto menu shortcut is invoked; no synthetic hit inputs. The strict mixed-onset report is independent of the manually inspected gameplay result and never qualifies per-hit A/V sync. The 64-note dense Auto run reached Perfect/100%, but its strict mixed-onset report failed (65 detected events for 64 notes). Do not treat this as a full dense capture pass.

For independent waveform inspection, the stable Auto runner now saves bounded, timestamped first-channel mixed PCM to mixed-waveform.abw in the evidence directory. Run `python3 stable_waveform.py EVIDENCE/mixed-waveform.abw --pattern dense` (NumPy required). This is a diagnostic-only 5 ms spectral detector with a short release period. It reports both full-session event count and whether exactly one isolated contiguous fixture sequence matches the original timing tolerance; no extra detections inside a sequence may be deleted. The strict online detector is unchanged. The raw trace is not a production recording or a separated audio stem.

The stable Auto runner also accepts `sliders` for an experimental eight-circle/eight-slider fixture (four single-span, four repeat sliders, 28 expected circle/edge onsets). It generates no external replay file for this pattern. The expected edge cadence is tested and fixture archive validated; native playback is not qualified yet because the isolated client's song selection retained the previous map. Do not use that attempt as slider coverage.

The slider fixture has now passed actual original stable offline Auto gameplay (16 perfect objects, 28 combo) and the strict 28-event mixed-audio cadence. For reliable selection after switching maps, prepare a fresh isolated fixture using scripts/prepare-stable-fixture.sh and move its generated seed-song directory outside Songs before running test-stable-auto.sh. Confirm the exact selected map in the private screenshot and compare the indexed fixture assets before starting Auto. The older multi-map selection failure remains documented. Independent waveform isolation on slider audio is not yet qualified.

The stable runner accepts `holds` for four-key Mania (eight taps, eight 500/750 ms sustained notes). Actual native Auto gameplay and strict 16-event tap/hold-head audio cadence passed; the independent waveform sequence passed too. This does not measure hold release sounds or establish individual A/V identity.

The native Auto runner accepts `rolls` for stable Taiko (eight taps, eight 500/750 ms drumrolls). Actual gameplay reached S/Perfect and 100% accuracy. Stable did not emit the custom narrowband test marker; the strict marker report remains failed. The original mixed waveform is available for `python3 stable_roll_energy.py EVIDENCE/mixed-waveform.abw`, a separate fixture-specific diagnostic that removes the known 440 Hz music bed and tests strong residual activity in tap/roll windows. It does not identify individual drum samples or roll ticks and is not physical A/V sync qualification.

### Real mixed-audio recording qualification

Run `APPBRIDGE_RECORDING_EVIDENCE_ROOT=/path/to/evidence scripts/test-recording-sync.sh 0` and repeat with `80` for a known source-delay challenge. This standalone test uses the ordinary SDL playback stream, an isolated PipeWire sink, GPU texture capture, and OBS's installed x264/AAC encoders plus MKV muxer. It does not require a modified game, direct PCM bus, live OBS profile, or recording upload. FFmpeg/ffprobe and NumPy decode both marker identities from the actual saved file; raw output and decoded-file relative timing are compared separately. Two initial runs qualified all eight markers and the known shift; a later baseline decoded all eight but had a duplicate raw audio marker, so its combined gate failed. See the integration evidence. This is a short synthetic fixture, not an actual game recording or a universal sync offset.

### Unmodified stable 720p gameplay recording

Set `APPBRIDGE_STABLE_RECORDING=1` when running the isolated stable Auto test (basic, dense, sliders or holds). The recording is real H.264/AAC MKV, 1280x720 at 60 fps, x264 veryfast CBR 4500 kbps, AAC 192 kbps. A private OBS scene aspect-fits the captured source into the canvas; the existing raw-video diagnostic callback is downscaled separately. This uses ordinary mixed PipeWire playback, not a modified client. The runner retains both raw and decoded reports, even when strict qualification fails. `python3 game_recording.py EVIDENCE/capture.mkv EVIDENCE/receiver.log --pattern sliders` checks decoded frame PTS and audio cadence separately; it does not certify per-hit A/V synchronization. Two actual slider recordings completed with perfect gameplay results, but neither passed the entire strict recording gate (see integration evidence).

## Everyday launch profiles

The launcher supports named local profiles (JSON under
`~/.config/appbridge/profiles/`, or `$XDG_CONFIG_HOME/appbridge/profiles/`).
They retain the exact executable and arguments, explicit graphics backend,
producer architecture, GPU source label and mixed audio selection hint.
No shell command is evaluated from the profile and existing profiles are
not silently overwritten.

```sh
./appbridge.py profile add osu-lazer --backend gl --capture-name osu-lazer --audio-name 'osu!' -- /path/to/osulazer.AppImage
./appbridge.py profile run osu-lazer
./appbridge.py profile show osu-lazer
./appbridge.py profile list
./appbridge.py profile run osu-lazer --dry-run
# Optional private endpoint (requires the 64-bit private capture build):
./appbridge.py profile run osu-lazer --socket /private/dir/capture.sock
```

Global `--prefix` (default `.deps/prefix`) and `--profiles-dir`
(default `$XDG_CONFIG_HOME/appbridge/profiles` or
`~/.config/appbridge/profiles`) options precede the subcommand; the
exported desktop entry records both explicitly. For a
desktop/menu shortcut, export the entry with
`./appbridge.py profile desktop osu-lazer` and install the resulting
`.desktop` file in your user applications directory. The entry refers to
the profile instead of embedding arbitrary application arguments. The
graphics backend is explicit (GL for the tested original lazer
configuration, Vulkan for the tested Winello/DXVK stable path); change it
if the application uses a different renderer. It is not renderer detection.

In OBS select Game Capture with the profile's capture label and PipeWire
Application Audio Capture with its audio-name hint. Keep audio mixed,
fit the video source to your canvas, and avoid a duplicate desktop-audio
copy. The profile does not create or change OBS scenes, select devices,
or change timing offsets. For stable, use an existing working Wine launch
command/prefix; do not point a production profile at the isolated tests.

For isolated mixed-audio continuity investigation, set
`APPBRIDGE_TEST_MIXED_SOURCE_TRACE=1` when running the stable recording
test, then run `python3 mixed_audio_health.py EVIDENCE/receiver.log
EVIDENCE/mixed-waveform.abw`. This compares the OBS source callback
timestamps and exact-zero sample counts with the final mixed waveform
and native OBS timestamp-discontinuity messages. It distinguishes a
complete trace from a retained prefix after overflow. These are
diagnostic observations, not an automatic offset or repair policy.

### Experimental buffer-clock and native NVENC qualification

The pinned PipeWire baseline is preserved. On PipeWire >=1.0.5,
`scripts/build-queue-audio.sh` builds a separate experimental module
from the exact pinned revision. It uses the per-capture-buffer
`pw_buffer.time` queue-cycle timestamp minus nominal block duration
when `APPBRIDGE_PW_QUEUE_CLOCK=1`, with a bounded diagnostic trace.
It does not reconstruct missing samples or assert device latency.
Invalid metadata uses the explicitly counted legacy fallback; this
experimental transition is not yet qualified for production.

```sh
scripts/build-queue-audio.sh
export APPBRIDGE_TEST_PW_MODULE="$(cat build/queue-audio-module-path)"
export APPBRIDGE_PW_CLOCK_TRACE=1
APPBRIDGE_PW_QUEUE_CLOCK=0 scripts/test-recording-sync.sh 0
APPBRIDGE_PW_QUEUE_CLOCK=1 APPBRIDGE_TEST_RECORDING_ENCODER=nvenc scripts/test-recording-sync.sh 0
```

These commands affect only the isolated recording test. Use
`python3 queue_clock_evidence.py EVIDENCE/receiver.log` to inspect
queue metadata and actual chosen timestamp discontinuities. The explicit
NVENC request checks native encoder registration and output start;
no silent CPU substitute. GPU conversion to NV12 activates OBS's
native H264 texture encoder on the tested RTX 2070 SUPER. Existing
x264 remains the default. AV1 and other hardware encoders are not
qualified by this test; capabilities must be discovered on each machine.
Actual 720p60 stable gameplay with queue-clock + NVENC passed mixed
audio cadence and frame PTS cadence over its hitsound interval; the full
recording gate still failed on a tail video gap. See integration evidence.

An additional opt-in experimental policy, `APPBRIDGE_PW_PRESERVE_GAPS=1`,
preserves short, sample-aligned timeline gaps in 48 kHz planar float
capture using explicitly counted neutral samples. It does not restore
missing audio. Duplicate empty buffers are discarded only when all
planes are marked empty and the interval exactly duplicates the prior
one; unsupported, overlapping or untrustworthy timestamps reset the
policy without rewriting the original block. The isolated test module
can deliberately omit one eligible 128-frame buffer every 96 callbacks
with `APPBRIDGE_PW_TEST_INJECT_LOSS=1`; never enable this on a real
recording. Both test modes require the queue-clock experiment. The
deliberate-loss comparison reproduced cumulative timestamp jumps
without recovery and eliminated them with recovery. A separate actual
stable recording eliminated those warnings too, but still failed
strict audio marker count and tail-video cadence checks. This is not
production-qualified.

### Windows virtual display exploration

The experimental [Zako sealed-channel diagnostic](docs/zako-vdd.md)
validates the Windows virtual-display frame ABI and builds a separate
x64 D3D11 consumer. Native driver/OBS qualification is still pending;
it is not an installed or production capture backend. No driver
installation or monitor configuration is automated.
