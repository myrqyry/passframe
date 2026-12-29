# AppBridge — current implementation and qualification

Current source reference: 5f3dd1e (persistent A/V channel, December 12, 2026). This page distinguishes
current implementation, installed artifacts, and historical experiments.
The dated evidence pages retain failed trials as well as successful ones.
Paths under build/ and .deps/ refer to local evidence/dependencies, not
files supplied in a clean Git checkout.

## Choose the capture path

| Path | Current state | Boundary |
| --- | --- | --- |
| Original application compatibility (GL/Vulkan + PipeWire mixed audio) | Qualified Linux fixtures and selected original-client sessions | Capture layer runs in the game; ranked compatibility not certified |
| Managed offline lazer Play View | Earlier installed pair; explicit attach/refresh, cached AppImage, native fence opt-in | Nested Gamescope window, not a new system-wide monitor |
| Persistent Display / Persistent Channel | Opt-in source-built video or mixed A/V source follows verified session leases; stable OBS source and dock health | Two-session native synthetic hardware qualification; not installed, no physical A/V sync guarantee |
| Independent nested display | Native host Wayland and optional authenticated rootful XWayland; dock owner lifecycle qualified | Apps must launch into the nested display; no guarantee for arbitrary apps |
| Mutter virtual monitor | Isolated GNOME GPU capture, owned source, dock and serialization qualified; local module installed | Requires compatible compositor; live Cinnamon X11 does not expose the service |
| Cooperative PCM and telemetry | Implemented, including isolated source-built client tests | Opt-in SDK research, not a requirement for original osu! |
| NVIDIA system-wide X11 monitor | Candidate EDID/configuration verified offline | No live activation, privileged changes or driver acceptance proof |
| Windows Zako | Portable ABI and cross-build verified | Native Windows shared D3D11 GPU fixture remains unqualified |
| Ratcast remote candidate | Optional native OBS encoded output and receiver passed in two isolated processes | Loopback only; disconnect stop/restart passed; optional timestamp-ordered playout, burst drain and saturated cancellation/explicit restart and opt-in receiver reconnect/sequential sender availability/media gap recovery qualified; residual skew, presentation drops, wire-level packet loss and long-duration load reliability unresolved; sender lock-free queue and controlled-load regressions passed; native H.264 NVENC/NVDEC qualified on RTX 2070 SUPER; ordinary receiver uses host transfers; separate opt-in synchronous NVIDIA EGL GPU source qualified on 320x180 loopback with zero host transfers and live source Synapse visitor; prior isolated 1080p graphics fidelity passed; optional sender panel button-driven x264/NVENC transport and isolated full OBS desktop menu/exit/occupied-port recovery qualified; GPU automatic reconnect qualified on 320x180 loopback; 20-second synthetic native 1080p60 NVENC-to-GPU playback fixture passed; long soak, real downstream consumer and production remote mode unqualified; [evidence](ratcast-qualification.md) |

## Use Play View

From an X11 session with matching installed OBS plugins and the qualified
hybrid GPU configuration:

```sh
appbridge play --appimage /path/to/osulazer.AppImage --monitor default
appbridge play --appimage /path/to/osulazer.AppImage --monitor default --native-fence
```

Open OBS and select Tools > Attach or Refresh Managed Play View.
This is the explicit-pair route, not automatic scene changes. With current
source-built capture and frontend modules, a Persistent Display or
Persistent Channel (A/V) can instead follow verified leases; add only
one receiving path for the session. See [persistent source setup](linux-play-view-obs.md#opt-in-persistent-video-source-and-live-dock).
Use a private offline profile, `--fresh` for a disposable profile,
`--import` for copied local beatmap/replay archives, and `--seconds`
for bounded testing. Omit monitoring for silent desktop playback;
`--monitor-latency-ms` (20–300, requires monitoring) is a request,
not a measured acoustic delay. See [session setup](linux-play-view-session.md),
[attachment](linux-play-view-obs.md), [managed reuse](linux-play-view-reuse.md)
and [installation/rollback](linux-play-view-deployment.md).

## Current GPU ownership model

1. Validate the new Gamescope node and negotiated DMA-BUF format.
2. Retain the producer buffer, export its implicit write sync-file, and
   defer an unsignaled fence through the PipeWire event loop (bounded polling
   fallback). The kernel sync-file status must confirm readiness before import.
3. Import the linear image on the Vulkan device matching the OBS GL UUID;
   convert into a reusable block-linear output allocation.
4. Confirm the independent Vulkan fence before releasing the input image
   and returning the PipeWire buffer. The worker uses sync-file wakeups with polling fallback;
   it drops newly arrived inputs while the single Vulkan/GL transaction is busy.
5. Reuse the exported descriptor and imported GL texture; copy to the private
   OBS back texture and fence GL completion.
6. Poll the GL fence by default. With `--native-fence`, use EGL sync-file
   notification to wake the PipeWire worker; the GL fence is still authoritative.
   A failed/missing notification falls back to polling. Teardown or mode
   renegotiation drains outstanding work before resource reuse/retirement.

One outstanding output slot matches the receiver's admission policy.
No promise of zero copy across GPUs, immutable full-frame identity, zero
overhead or physical A/V synchronization. No silent CPU fallback.

The split converter API at e38d2cb has independently verified
`begin()`, `complete(false)`, `complete(true)`, input image retention,
single-transfer optional Vulkan completion hints, and conservative drain.
The active worker now holds the actual PipeWire input lease across
`begin()` and `complete(false)`, releases it only after the authoritative
fence, then submits the GL copy. On removal, renegotiation or retirement it
drains without publishing stale work. Private frame traces preserve the
selected arrival ID across later dropped arrivals. Vulkan completion
sync-file wakeups are enabled by default on the Vulkan path; the independent
fence remains authoritative. Early wakeups use polling for the current frame;
an unavailable/invalid/failed/expired notification permanently reverts the
source to 2 ms polling and stops further semaphore exports. A two-second
completion deadline enters conservative error drain (which can itself block
on a hung driver). Native EGL notification remains independent.
Producer implicit-fence waiting is asynchronous on the live Vulkan
worker: a 100 ms deadline fails closed if the fence is still unsignaled,
and unread leases may be cancelled without submitting GPU work. On
removal, do not requeue the removed buffer. Real mode changes with held
producer and submitted Vulkan leases are qualified below. Private producer timeout/error injection fails closed, returns the unread
lease and clears the source. Vulkan missing/error/registration notifications
fall back once, while an injected premature immediate-signal hint still
requires actual fence completion. Synthetic NVENC recording now passes;
representative stock-client replay gameplay remains open before deployment. The standalone converter
fixture retains the synchronous compatibility wrapper; the worker does not
call it.


## Optional Synapse GPU frame exchange

The completed private OBS texture can be borrowed via the source-scoped
`synapse_gpu_frame_provider_v1` callback, using the canonical standalone
Synapse header. A strong source reference, same graphics context, opaque
SDR RGBA, direct unfiltered source and read-only scoped GPU work are
required. The provider does not perform a new capture, retain consumer
resources or wait for workers. Publication sequence/time describe the
completed front surface, not a tick-stable revision or physical timing.
FrameBridge uses its own staging surface at matching dimensions and
falls back to ordinary rendering otherwise. No shared daemon or
cross-process/device handle, mandatory dependency, or GPU-native Sight
or HyperShader integration yet.

## Historical GPU evidence matrix — December 6 checkpoint

Latest host: Linux workstation, OBS 32.2.0, RTX 2070 SUPER, NVIDIA 620.73.04,
AMD Radeon Raphael compositor, X11/PipeWire. Historical earlier host
and driver versions are retained on the corresponding evidence pages.

| Checkpoint | Result | Evidence directory or log (local) |
| --- | --- | --- |
| Cached original AppImage launch | Cold/warm launch pass; read-only mount; 311 MiB shared extraction, 42 MiB per retained session | build/play-session.jtdv6rdn, build/play-session.vpqgutyz |
| Persistent output allocation, descriptor and OBS import | Exact RGB across sizes; single allocation/import at steady geometry | build/display-timing-0.gSmZHC |
| Persistent Vulkan command buffer/fence | One of each across 970 completed submissions | build/display-timing-0.j7gzTt |
| EGL native completion hint | Native 0.462 and 0.473 ms median fence-to-publication versus same-binary polling 2.106 ms; no general A/V improvement claim | build/display-timing-0.uppcJB, build/display-timing-0.z6MIZz, build/display-timing-0.h3EMJY |
| Five simulated notification faults | Single persistent fallback per case, 8/8 markers each, zero rejects | See [lineage](linux-play-view-frame-lineage.md#native-fence-fault-qualification-2026-12-03) |
| Pending source retirement | 8 lifetimes, two resolutions, 248 native fd closes, no close errors; initial +2 process sync-file ownership unresolved, no later growth | build/display-lifecycle.QsMcpqn1, build/display-lifecycle.6cAMTrX6 |
| Same-source renegotiation | 720p → 540p → 720p; 93 submissions, 90 publications, 3 drains; zero rejects/fallbacks | build/display-resize.62Kx0iPR |
| Actual original lazer native opt-in | 1320 events/publications, 5 drops, zero rejects/fallbacks, mixed audio and retirement pass | build/play-native-opt-in.4OJdYyYw |
| Installed display + managed scene reuse | Native 1340 publications, polling 646; both media/cleanup pass; outer position retained | build/play-native-install.F8dn4j5r |
| Vulkan semaphore feasibility | 8 real exported sync-files, 8 exact GPU readbacks | build/vulkan-async-probe-nvidia.log |
| Split converter | Real exact pixels, overlap rejection, single hint transfer and pending drain; synchronous wrapper parity | build/vulkan-split-green.log, build/vulkan-split-no-hint.log |
| Prior synchronous stream regression | 930 submissions/early returns, 929 publications, 14 drops, 0 rejects/fallbacks, 8/8 markers | build/display-timing-0.26INBm |
| Async worker first private run | 991 collected, 990 published, 4 drops, 0 rejects, 8/8 markers, valid frame lineage | build/display-timing-0.JuUdBg |
| Async worker with completion deadline | 980 collected and published, 7 drops, 0 rejects, 8/8 markers, valid frame lineage; conversion p50 2.795 ms including polling | build/display-timing-0.3dUNUd |
| Pending Vulkan retirement with EGL notifications | Four recreated sources; 124 input leases returned, 120 publications, four pending leases drained, zero rejects; initial +2 sync-file descriptors, no later growth | build/display-lifecycle.CUrg7odr |
| Vulkan wakeups initial | 999 conversions, 997 confirmed notifications, two early wakeups, 0 fallbacks/rejects; 8/8 markers | build/display-timing-0.KvaPdR |
| Simulated notification registration failure | Single persistent polling fallback; 984 conversions, 983 publications, 0 rejects, 8/8 markers | build/display-timing-0.BEis9w |
| Pending Vulkan notification retirement | Four real pending watch retirements, 124 input leases returned, 120 publications, no rejects/fallbacks, initial +2 sync-fds and no later growth | build/display-lifecycle.xQJVZLYK |
| Same-binary comparison | Polling/native conversion median 2.773/1.365 ms, p95 2.984/2.341 ms; arrival to first render median 12.805/12.011 ms; 994/980 conversions, zero rejects, 8/8 markers each. One synthetic pair, not a physical latency or gameplay claim. | build/display-timing-0.ZAaxgW, build/display-timing-0.XgQbqx |
| Asynchronous producer fences | 993 accepted/converted, two genuinely deferred producer fences, zero errors/fallbacks/rejects, 992 publications, all eight A/V markers, valid lineage | build/display-timing-0.EHvBtT |
| Held producer lease resize | 720p to 540p to 720p; 93 accepted, 90 submitted/published, three unread leases cancelled (two removed, one returned), zero rejects; three actual output allocations | build/display-resize.zMsVW48o |
| Held submitted Vulkan lease resize | 720p to 540p to 720p; 93 conversions, 90 published, three drains (two removed, one returned), three completion watches retired, zero rejects | build/display-resize.dzkiv45V |
| Split converter regression | Exact RGB at both geometries, nested rejection, failed-slot retirement, pending drain and native hints passed | build/producer-fence-vulkan-test.log |
| Producer timeout/error | Each returned the failed unread lease after 30 publications, submitted no 31st GPU conversion, cleared source geometry; expected receiver exit 1 | build/display-timing-0.NLLxkA, build/display-timing-0.YuRP1L |
| Vulkan missing/error/registration | One persistent fallback per injection; 967/990/987 conversions, zero rejects, 8/8 markers each | build/display-timing-0.UoTn2L, build/display-timing-0.PxNNwY, build/display-timing-0.DyBE4i |
| Premature immediate-signal hint | 985 conversions, 984 publications, three early wakeups, zero rejects/fallbacks, 8/8 markers; simulated hint only, not a real -1 export | build/display-timing-0.YmDoF8 |
| Synthetic NVENC load | 1017 conversions, 1016 publications, 0 rejects; H.264 720p60/AAC 48 kHz, 1022 encoded frames, zero output drops, 37 OBS lagged/7 skipped; both exits 0 | build/display-benchmark-record.13jvFD |
| Scoped GPU exchange | Actual AppBridge provider + production FrameCapture: four exact 720p RGBA comparisons, four native-size accepted visits and zero resized visits; 992 conversions, 991 publications, zero rejects, eight A/V markers | build/display-timing-0.Pi1tUQ |

At that historical checkpoint, the installed frontend/display pair was d17b3c2. Full startup of the then-newest OBS GUI binary was not tested;
the private receiver exercises the attachment implementation and actual
installed display. Raw and synthetic tests are not substitutes for
gameplay, physical latency or encoder-loaded performance measurements.

## Build, qualification and documentation index

See the [root build](../README.md#build-and-run) and [adapter build and
GPU test commands](../adapters/linux-display/README.md).
The December 15 local regression at 5f3dd1e passed 192 Python unit tests,
13 root CTests and one frontend discovery CTest, with both Vulkan and
non-Vulkan display builds. These tests are separate from the historical
hardware fixtures and optional Ratcast suite. Use the exact fixture requirements and distinguish
test-only builds from deployment artifacts.

- GPU and display: [initial failed gate](linux-virtual-display.md),
  [hybrid](linux-display-hybrid.md), [driver preflight](linux-play-view-gpu-preflight.md),
  [independent Play View](linux-play-view.md), [nested display](linux-independent-display.md),
  [X11 compatibility](linux-nested-x11.md), [Mutter](linux-mutter-virtual.md),
  [VKMS guest](linux-vkms-guest.md), [NVIDIA system display](linux-nvidia-system-display.md),
  [Zako](zako-vdd.md).
- Timing and recording: [frame lineage](linux-play-view-frame-lineage.md),
  [event timing](linux-play-view-timing.md), [continuous session](linux-play-view-session-timing.md),
  [buffering retest](linux-play-view-buffering-retest.md),
  [corrected clock](linux-play-view-corrected-clock.md),
  [mixed audio](linux-play-view-audio.md), [audio interruption trace](linux-play-view-audio-trace.md),
  [synthetic benchmark](linux-play-view-benchmark.md),
  [original lazer](linux-play-view-lazer.md), [NVENC recording](linux-play-view-lazer-recording.md),
  [native replay gate](linux-play-view-native-replay.md).
- Application and SDK: [osu! integration](osu-integration.md),
  [custom ruleset telemetry](rhythm-telemetry.md).

## December 12 persistent channel and December 15 local verification

At 5f3dd1e, the actual two-session Wayland/Gamescope persistent A/V
fixture preserved the public source UUID, item, filter, mixer mask and
volume. It produced 181/159/152 visible/changing/audible observations
in the first session and 121/102/110 in the second, with zero invalid
audio blocks. Mute/unmute, black/silent retirement, live dock health,
distinct serials and both controller cleanups passed; default sink
unchanged. The PipeWire provider emitted retirement errors. This was
synthetic hardware capture, not gameplay or physical sync qualification.
The explicit legacy pair and persistent video-only source remain
available. See [attachment](linux-play-view-obs.md).

On December 15, the existing local Release configurations passed
192/192 Python tests, 13/13 root CTests and 1/1 frontend discovery.
Both display variants and the frontend built successfully. SHA-256
verification of the retained persistent-display.0T5Pdm receipt
matched all three current files: the built display module, native
persistent-dock probe and installed PipeWire audio provider. This
binds the earlier successful hardware fixture to the same binaries;
the physical two-session test was not rerun. Read-only inspection
confirmed the installed display/frontend still match the December 7
deployment hashes, not the new persistent-source build. No installed
files, default sink, live OBS settings or game data were changed.

Ratcast's separate December 12 native suite passed 36/36, including
20-second 1080p60 loopback, and GPU automatic reconnect at 320x180.
See [Ratcast qualification](ratcast-qualification.md) for the actual
delay, publication lateness, backpressure and audio observations.
Neither that suite nor the physical GPU fixtures were rerun as part
of the December 15 portable regression. No hosted CI results exist
for this private development repository. The clean-source staging script
also built the two-module candidate at 5f3dd1e, passed frontend discovery,
verified dependency resolution, module exports and SHA-256 readback.
This candidate was not installed or loaded into a live OBS profile.

## Open qualifications

Original-client gameplay and full strict recorded timing remain distinct
from startup/menu success. Selected native stable Auto and isolated
cooperative replay fixtures passed their narrower gameplay/audio gates;
some strict dense/recording gates failed. Stock lazer replay import and
decoded-file checks do not prove playback without the actual complete
hitsound sequence. Queue-clock/gap preservation is experimental.
Repeat matched capture-off/on tests with representative encoder load and
measure physical presentation/input/audio latency before promoting defaults.
No changes to ranked clients, personal game data, or live OBS settings
are required for these experiments.

## Actual Sight + FrameBridge exchange (2026-12-07)

`bash adapters/linux-display/qualify_gpu_sight.sh ../<peer-checkout>
../live-latent-lab-sight` (one shell command) loads the real built Sight
module and uses the production FrameCapture implementation with a
private traced AppBridge source. The test waits for the eighth visual
marker and 500 ms settling before attaching the real luminance filter,
so raw A/V marker qualification precedes the deliberate visual change.
With Sight attached, FrameBridge sees processed grayscale through
ordinary filtered capture rather than bypassing it; Sight borrows
the immediately upstream AppBridge texture. Removing Sight restores
FrameBridge's direct borrowing and original green fixture pixels.

Evidence build/display-timing-0.pgDxN8: 49 accepted visits in filtered
phase, 48 completed native luminance operations, 46 grayscale snapshots
of 47 visible; 12 direct visits after removal, 11 green snapshots of
12 visible. 979 conversions and publications, nine input drops, zero
rejects, eight audio and eight video marker IDs, both exits zero. Module
hashes and private configuration in build/gpu-sight-pair.A9U396.
This is a real three-component synthetic hardware acceptance, not
stock gameplay, neural inference or a loaded FrameBridge frontend/Lua
module qualification. No installation or publication.

Two-consumer private timing decomposition, including unfavorable earlier
tails, is recorded in docs/linux-play-view-benchmark.md.

### FrameBridge bounded immutable snapshot retest

After FrameBridge 8ad4243, the actual three-component hardware test
again passed: 50 accepted borrowed visits during Sight attachment,
49 completed native luminance operations, 46/47 visible grayscale
snapshots; 12 direct visits after removal, 11/12 visible green
snapshots. 980 conversions/publications, six input drops, zero
rejections, all eight A/V markers, both exits 0. Evidence
build/display-timing-0.T9bijS. Concurrent pixel-reader benchmark
documented in docs/linux-play-view-benchmark.md; no general speedup
or zero-copy CPU readback claim.

### Actual HyperShader graph consumer — 2026-12-07

Private `bash adapters/linux-display/qualify_gpu_hyper.sh ../<peer-checkout>
../hypershader /path/to/hypershader.so` (one shell command) loads the
actual graph module, production FrameCapture and traced AppBridge
source. Before filter attachment all eight visual and audio IDs are
preserved. Adjacent graph copies the raw opaque SDR input into its
owned existing GPU input texture during the visit, then processes it;
FrameCapture respects the filtered result. Green source becomes red
using the actual two-pass graph, then green again after removal.
146 accepted graph-input visits, 47/48 red snapshots, 12 direct
FrameBridge visits after removal, 11/12 green snapshots, 984
conversions/publications, six input drops, zero rejects, both exits 0.
Evidence build/display-timing-0.K8XXJW and build/gpu-hyper-pair.9H8FoW
(module hashes, private config). Physical RTX 2070 SUPER OpenGL.
HyperShader suite 12/12 native graph cases, actual module build.
This is not a four-way simultaneous test, neural inference, an
encoder/gameplay benchmark or a measured speedup. No installation.

### Four-component filter order qualification — 2026-12-07

Private `qualify_gpu_chain.sh ../<peer-checkout> ../live-latent-lab-sight
../hypershader /path/to/hypershader.so` loads both real filter modules,
production FrameCapture and traced AppBridge source. The eighth visual
marker and a settling interval precede attaching the two filters. The
graph rotates RGB (green becomes red), so luminance before the graph
must yield gray 150, whereas luminance after it must yield gray 76.
The test checks actual upstream target order, 15 sampled RGBA pixels
per snapshot, at least three completed Sight operations and accepted
provider visits, then raw green after removal. No raw bypass of an
intervening filter is acceptable. Only the adjacent consumer borrows.

Initial Sight-first passed. HyperShader-first timed out, receiver 124
and producer 0 (build/display-timing-0.JZfbMM). A private debugger
reproduction (build/display-timing-0.Ruy7To) stopped in NVIDIA
render-target binding, with FrameCapture -> Sight -> HyperShader on
the stack. Sight was opening a default effect around a non-CUSTOM_DRAW
upstream filter. Sight 48b233f preserves nested effect ownership;
focused RED seven nested-effect violations, GREEN zero, eight focused
tests and physical GPU fixture passed.

Final same-binary sequence on RTX 2070 SUPER:
| Order | Shared visits | Sight completions | Matching / 48 | Raw restored / 12 | Publications | Input drops |
|---|---:|---:|---:|---:|---:|---:|
| HyperShader then Sight | 61 | 54 | 45 | 11 | 923 | 22 |
| Sight then HyperShader | 52 | 52 | 46 | 11 | 971 | 15 |

Each run restored 12 direct FrameCapture visits, zero rejects,
eight audio/video IDs and both process exits zero. Evidence
build/gpu-chain.fcWEqB (module hashes), build/display-timing-0.VowfQ8
and build/display-timing-0.KoGjDs. Full AppBridge 186 Python + 14
CTests pass. Sight 8 focused CTests pass. Tests use separate
synthetic runs, loaded Sight and HyperShader, actual capture provider
and linked FrameCapture implementation (not loaded frontend/Lua).
No NVENC, actual gameplay, general speedup or zero-copy claim.
No installation/push.

### NVENC four-component chain recording qualification

Run the same private chain harness with
`APPBRIDGE_TIMING_RECORD_DIRECTORY=/path/to/existing/private/directory`.
It records 1280x720/60 Hz H.264 via obs_nvenc_h264_tex and 48 kHz stereo
AAC to a new unique MKV outside the source tree. The timing runner
still checks raw OBS marker identity, clock metadata, private audio
routing, producer exit, recovery and receiver exit. The decoded-file
gate independently decodes video and audio (bounded diagnostic size),
validates codec/track duration, increasing video PTS and continuous
audio PTS, all eight complementary-nibble and dual-tone identities,
and 15 spatial samples per decoded picture for the expected order-
dependent grayscale and subsequent restored green. Existing 18 ms
raw-versus-decoded A/V-difference tolerance is unchanged. This is
not absolute/physical synchronization or per-hit gameplay latency.

Actual RTX 2070 SUPER evidence (same built modules and receiver):
| Measurement | Sight then HyperShader | HyperShader then Sight |
|---|---:|---:|
| Recording duration s | 17.017 | 17.017 |
| Decoded H.264 frames | 1020 | 1020 |
| Decoded stereo sample frames | 816128 | 816128 |
| Decoded A/V IDs | 8/8 | 8/8 |
| Max added decoded-vs-raw A/V difference ms | 17.332186 | 16.991787 |
| Expected grayscale frames | 109 | 111 |
| Subsequent restored green frames | 201 | 192 |
| Encoder reported total / dropped | 1023 / 0 | 1023 / 0 |
| OBS total / lagged / skipped | 1117 / 51 / 26 | 1104 / 70 / 50 |
| AppBridge published / dropped / rejected | 1009 / 24 / 0 | 943 / 45 / 0 |
| Shared visits during filters | 51 | 55 |
| Sight completed | 50 | 52 |

Evidence build/gpu-chain.Yerec7 and build/display-timing-0.ZcVif5,
build/display-timing-0.Wc5eJR. Both receiver/producer exit 0; both decoded
gates passed. MKVs retained on Windows drive at
<windows-drive>/appbridge-chain-record.axi4PH/ with the evidence
directory basenames. These are synthetic recordings with filters
attached after marker eight; markers qualify the pre-filter part and
decoded pixel checks qualify the later filtered part. No claim of
zero overhead: rendering lag/skips and input drops are real and
distinct from encoder-reported drops. One-frame added A/V difference
is within the existing 18 ms diagnostic tolerance, not proof of no
added latency. No actual replay, neural inference, all-platform or
long-duration stress qualification. No install/push.

### Native completion under encoding load

Native EGL notification mode (previous capture binary) passed both
actual four-component order recordings independently:
hyper-first 1020 publications, 16 input drops, OBS 39 lagged/12 skipped;
sight-first 1020 publications, 15 drops, OBS 32 lagged/10 skipped.
2040 decoded H.264 frames, all 16 video/audio identity pairs, valid
filtered/restored colors, no encoder drops/rejects, no native fallbacks.
Evidence build/gpu-chain.wu1tpm, build/display-timing-0.E2R9xu/.qXZY0O.
Recordings <windows-drive>/appbridge-native-record.o7yoJE.
The HyperShader binary changed since the previous polling trials, so
those runs do NOT establish a matched performance improvement.

Matched hyper-first pair with frozen module and receiver binaries
(hash checks before/after): build/native-record-match.wf8Af9,
build/display-timing-0.Yvq4HW (polling), .lPGWZ0 (native).
Both recordings passed independent decode gates, 1020 decoded frames
each, eight A/V identities each, correct gray/restored green, no
encoder drops/rejects. Native fell back once after 648 armed and
647 successful events; the prior binary did not log the fallback
reason. Recordings <windows-drive>/appbridge-native-match.YeWFvT.

| Measurement | Polling | Native with fallback |
|---|---:|---:|
| Completion-to-publication median ms | 2.120 | 0.575 |
| Completion-to-publication max ms | 116.680 | 137.065 |
| Arrival-to-first-render median ms | 12.606 | 10.595 |
| Arrival-to-first-render p95 ms | 20.119 | 21.883 |
| Graphics acquisition max ms | 151.812 | 197.934 |
| Published frames | 999 | 951 |
| Input drops | 20 | 31 |
| OBS lagged / skipped | 38 / 18 | 67 / 41 |

These trials motivate deadline recovery, not a speedup claim or
default promotion. Polling remains the managed launcher default;
`--native-fence` explicitly requests notifications, `--no-native-fence`
explicitly selects polling, old two-line endpoint unchanged.
The new real-fd late-delivery recovery is independently verified
in the native fault harness, see docs/linux-play-view-frame-lineage.md.
No matched encoder test of the corrected binary yet, no gameplay
or physical latency claim, no installation or push.

### Corrected native completion with NVENC and stock client

Corrected binary 6ecccaf, same frozen HyperShader/Sight/receiver as
native-record-match.wf8Af9 and identical shader in its permitted data
directory. First attempt (build/display-timing-0.udW2pF) failed because
the frozen shader path was outside the module data directory; the
security policy correctly rejected it. No loader policy changes.
Retry build/display-timing-0.v8xRxx (suite native-corrected.jjWiys)
passed actual hyper-first four-component NVENC recording and
independent decode: 1044 armed/1043 native events, 0 fallbacks,
1043 publications, 11 drops, 0 rejects; OBS 15 lagged/4 skipped;
encoder 1023 total/0 dropped. 1020 decoded H264 frames, all eight
video/audio IDs, 97 expected gray and 188 restored green frames,
max added raw-vs-decoded A/V difference 17.314 ms, valid PTS, both
exits 0. Single successful trial, not a stable comparative speedup;
polling remains default. MKV retained on Windows drive in
appbridge-corrected-record.9wWLfB.

Stock qualification now tests a fresh private source-built module,
fingerprints dependencies, supports an external recording directory,
and requires independent stock runtime replay-screen evidence.
Actual current-build stock menu negative control
build/native-gameplay.uCNphq: 1383 native completions, zero
fallbacks/rejects, 1560 decoded frames, encoder/media pass; imported
fixture but no replay screen, raw and decoded only one onset.
Expected qualification exit 1. Both processes exit 0, hashes unchanged,
clean retirement. See docs/linux-play-view-native-replay.md.
No actual gameplay proof, installation or push.

### Installed display update (2026-12-07)

The display candidate built from ef69b31 is installed, with matching
unchanged frontend and audio binaries. Actual installed hash matches
the source-built stock-client recording test; isolated missing-node
load control passed (112 black callbacks). Backup, exact hashes and
rollback in docs/linux-play-view-deployment.md. OBS was closed during
replacement and was not restarted. Actual live replay qualification
still open; polling remains default.
