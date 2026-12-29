# Diagnostic video frame lineage (2026-12-02)

The NVIDIA driver is 620.73.04 and the graph quantum override remained
zero in both runs (48 kHz, default/minimum 1024, maximum 2048).
At the initial Dec 2 checkpoint the converter was separate in-progress
work; it is now tracked. build_frame_trace.py snapshots
the current experimental source files under build/, hashes each input,
and applies narrowly checked instrumentation hooks only to the copy.
It requires the tracked Vulkan/presentation files and matching hook
anchors; it is not a standalone production adapter. Do not install the
instrumented snapshots. No live OBS installation is changed.

Run the builder, then set APPBRIDGE_DISPLAY_TEST_MODULE to the emitted
TRACE_MODULE path, DISPLAY=:0, XDG_RUNTIME_DIR=/run/user/1000,
PIPEWIRE_LATENCY=256/48000. Run qualify_timing.sh with 0 and 80.
Run frame_trace_report.py on each completed evidence directory.
Each trace uses separate fixed-capacity worker and render arrays,
local ingress identities, raw SPA metadata, monotonic CPU times,
and OBS frame timestamp. Dump only during source destruction.
No allocation, file I/O or extra locks per traced frame. Instrumented
build overhead was not independently benchmarked.

## Actual measurements

Snapshot: build/display-frame-trace.yvt9vfcf (source hashes retained).
Trials: build/display-timing-0.FubyVU and build/display-timing-80.F2zA1J.
Both clean exits, 8/8 exact audiovisual markers, zero rejected buffers.
Trace counts:
- baseline: 991 arrivals / 981 submissions / 980 publications /
  1000 render callbacks, 944 unique frames drawn.
- delayed: 988 / 981 / 980 / 997 callbacks, 957 unique frames drawn.
- zero trace overflow; increasing sequence; every raw metadata PTS
  is -1 (unavailable), not a compositor or presentation clock.

Milliseconds, p50/p95:
- conversion: 2.628/4.236 and 2.592/3.969
- graphics lock, published frames: 0.033/0.075 and 0.027/0.058;
  max 2.001 and 1.401. The apparent 96.402/83.117 ms lock stalls
  occurred on the final unpublished frame, not on a displayed frame.
- GL submission: 0.419/0.555 and 0.394/0.538
- submission-to-publication (fence polling and lock included):
  2.591/2.948 and 2.579/2.868
- publication-to-first-render: 7.382/15.275 and 8.054/15.378
- arrival-to-first-render: 13.339/21.155 and 13.807/21.269

Each of the 16 output video marker timestamps matches exactly one OBS
source render timestamp. Correlating that frame ID to ingress and
publication shows source-marker-to-arrival median 23.753/24.171 ms;
arrival-to-publication median 5.868/5.565 ms; publication-to-marker-
render median 7.779/3.169 ms. These are separate medians, not additive.
Source marker occurs before application swap; no physical scanout
or actual compositor presentation timestamp was measured. The
source-to-arrival interval includes upstream rendering/compositing
and selection of the frame actually drawn by OBS.

Strict timing pair FAIL: measured source shift 81.646 ms, output
shift 45.730 ms, transport bias change -33.418 ms, residual p95
20.636/10.581 ms. Nominal audio difference changed 41.501 to 2.310 ms;
video changed 39.674 to 33.902 ms. Between-session audio clock
anchoring/buffering remains the largest observed contributor to
this pair's bias, not steady-state graphics-lock contention.

New runner retains module SHA256 and disallows comparing different
known module hashes/configurations. Old reports without hashes remain
readable, but cannot compare against new reports with hashes.
Next isolate the between-session clock bias with a within-session
delay challenge, then measure the physical input/output path and
qualify actual gameplay. No production sync offset or buffering
change justified by these diagnostics.

## Reusable Vulkan output slot (2026-12-03)

The synchronous worker already admits at most one outstanding GL
copy; retain one geometry-keyed Vulkan export image instead of a
larger ring. The output lease is held until the existing GL fence
completes (or conservative teardown drain). On reuse, explicitly
acquire foreign queue ownership from GENERAL, copy, and release
back to foreign ownership. Reject overlapping leases and retire
on unsuccessful Vulkan submission. Reallocate only on geometry
change, also caching the geometry capability checks. Input import,
output fd export, GL import and command/fence allocation still occur
per frame; GPU fence polling is unchanged.

The real display-vulkan-test fixture first failed against the old
converter (overlapping output lease admitted), then passed with five
changing pixel patterns at 1280x720, 1280x720, 37x19, 37x19, 1280x720:
exact RGB/opaque alpha, borrowed input fd intact, overlapping lease
rejected, exactly three output allocations. Logs in
build/vulkan-pool-{red,green}.log. Vulkan ON/OFF builds, 164 Python
and 13 native tests passed.

Fresh traced synthetic 0ms trials, same host/driver and graph-clock
configuration, pooled first then baseline; uncontrolled host load.
Baseline snapshot build/display-frame-trace.yvt9vfcf hashes match all
seven source inputs at pre-change HEAD 67d309c. Pooled snapshot
build/display-frame-trace.32q_a1zc. Evidence directories:

| Metric | Baseline uSEtMr | Pooled LZYdAc |
|---|---:|---:|
| Submitted / published | 936 / 935 | 946 / 945 |
| Dropped / rejected | 33 / 0 | 16 / 0 |
| Early producer returns | 936 | 946 |
| Output allocations | 936 (by prior implementation) | 1 (counter) |
| Conversion p50 / p95 ms | 3.110 / 9.718 | 2.118 / 5.838 |
| Fence to publication p50 / p95 ms | 2.779 / 5.036 | 2.266 / 3.125 |
| Arrival to first render p50 / p95 ms | 15.965 / 23.941 | 13.650 / 21.576 |
| A/V residual p95 ms | 14.563 | 24.613 |

Both build/display-timing-0.uSEtMr and build/display-timing-0.LZYdAc
passed 8/8 identity matches and strict frame lineage; no rejected
buffers, producer/receiver clean exits, no available presentation PTS.
Pooling eliminated repeated output allocation in the exercised path;
latency observations are a single uncontrolled comparison, not a
performance bound (pooled conversion p95 also exceeded the earlier
historical 4.236ms baseline, and its maximum increased versus the fresh
baseline). No sync improvement, physical latency, or gameplay claim.
No live module installation. Next cache output import/export wrappers
with the same lease lifetime, then investigate event-driven completion.

## Persistent export descriptor and OBS import (2026-12-03)

The output generation now owns its DMA-BUF export descriptor and
cached OBS texture. Export once at successful allocation; import
lazily with the graphics context held. The source borrows the texture
only for the existing output lease and releases the borrow after GL
completion. Direct producer imports retain their former ownership.
Geometry replacement destroys the old GL wrapper under the graphics
lock, closes the fd, then destroys Vulkan storage; the worker retires
the cached generation after the final drain. No persistent input
imports or asynchronous fences yet.

GPU fixture red: previous converter imported five changing frames
five times instead of three generations (build/vulkan-wrapper-red.log).
Green: five exact RGB/alpha frames, three allocations/imports,
retained descriptor remains open, repeated texture access stable,
overlapping lease rejected (build/vulkan-wrapper-green.log).
Vulkan ON/OFF builds, 164 Python and 13 native tests passed.

Traced trial build/display-timing-0.gSmZHC, snapshot
build/display-frame-trace.1ar_ux8c, compared with preceding pooled
trial LZYdAc. Both 8/8 marker identities, zero rejected buffers,
clean exits and valid frame lineage. New trial has 966 submissions,
965 publications, 966 early returns, 9 drops, one output allocation
and one successful OBS import (worker telemetry). One descriptor
export per successful allocation by construction. No trace overflow.

| Metric | Prior pool | Persistent wrappers |
|---|---:|---:|
| Conversion p50 / p95 ms | 2.118 / 5.838 | 1.758 / 2.879 |
| GL submit p50 / p95 ms | 0.495 / 1.040 | 0.086 / 0.155 |
| Fence-to-publication p50 / p95 ms | 2.266 / 3.125 | 2.108 / 2.157 |
| Arrival-to-first-render p50 / p95 ms | 13.650 / 21.576 | 12.560 / 19.885 |
| A/V residual p95 ms | 24.613 | 19.923 |

Uncontrolled single trials, not a latency bound or gameplay/physical
sync claim. Next reuse command buffer/fence on the synchronous worker,
then separately investigate event-driven completion; retain explicit
producer and consumer synchronization. No live OBS install.

## Persistent synchronous command slot (2026-12-03)

Allocate a command buffer and completion fence once per Vk worker.
Reset the command pool and fence only following successful completion;
retain the existing synchronous wait and device drain on error. Nested
recording is rejected and any failed slot is permanently retired. The
fixture checks the actual allocation calls and completion counts on both
producer and converter devices. Previous path failed the allocation
count regression (build/vulkan-command-red.log); new path passes five
changing exact RGB/alpha frames, nested rejection, and retirement after
an injected recording exception (build/vulkan-command-green.log).
Actual submit/timeout failure injection remains unqualified.

Traced Gamescope/OBS trial build/display-timing-0.j7gzTt, snapshot
build/display-frame-trace.58tg3vww: 970 completed Vulkan submissions,
one command allocation, one fence allocation, one output allocation,
one OBS import. 970 early returns, 969 publications, 6 drops, zero
rejections, 8/8 A/V identities, valid lineage and clean exits. Vulkan
ON/OFF builds, 164 Python and 13 native tests pass.

| Metric | Previous wrappers gSmZHC | Persistent command j7gzTt |
|---|---:|---:|
| Conversion p50 / p95 ms | 1.758 / 2.879 | 1.654 / 4.444 |
| GL submit p50 / p95 ms | 0.086 / 0.155 | 0.110 / 0.181 |
| Fence-to-publication p50 / p95 ms | 2.108 / 2.157 | 2.128 / 4.834 |
| Arrival-to-first-render p50 / p95 ms | 12.560 / 19.885 | 13.324 / 20.981 |
| A/V residual p95 ms | 19.923 | 31.023 |

Allocation churn reduced by construction and counters; uncontrolled
single-run timing comparison shows mixed results, not a speed or sync
qualification. Next investigate supported EGL native fence / sync-file
completion and PipeWire loop integration, retaining a qualified fallback
and bounded shutdown. Do not replace the existing wait without evidence.

## Local installation and native fence experiment (2026-12-03)

Installed the qualified 2018cce synchronous module into the existing
user plugin directory while OBS was closed. Previous binary preserved
in build/display-install.ttsEveTV/previous.so; installed hash
79b5f49b66afc14556cfccfdc67a8a83372b62705c06ca45fc2c368b49040991
matches the build. Isolated libobs missing-serial load test passed,
no profile or scene change. Full OBS UI startup not exercised.

The subsequent experiment is opt-in via diagnostic_native_fence
(Vulkan path only), tested with APPBRIDGE_DISPLAY_NATIVE_FENCE=1.
An EGL_ANDROID_native_fence_sync export in the current OBS graphics
context yields a validated sync_file fd. PipeWire watches it for
readiness; a native notification is only a wakeup hint, never replaces
the authoritative GL fence check. The worker unregisters the watch
and closes the fd before returning the output lease. Unsupported or
failed export/registration, erroneous or missing wakeup, or an early
notification falls back to the original polling path; the nominal
watchdog is 20ms with loop scheduling granularity. Drains still use
GL completion. No asynchronous Vulkan producer submission yet.

Strict APPBRIDGE_TEST_NATIVE_FENCE=1 GPU fixture passed five real
native-fence exports/signals, kernel sync_file status and exact pixel
checks (build/native-fence-green.log). Default fixture does not
require an optional EGL extension on other hosts. Vulkan ON/OFF
builds and 164 Python / 13 native tests passed. Trace snapshot
build/display-frame-trace.mf_z4gq0, run build/display-timing-0.uppcJB:
968 armed, 967 events, zero fallbacks, one final drained copy;
968 submissions/early returns, 967 publications, 4 drops, zero rejects,
8/8 A/V markers, valid lineage and clean exits.

| Metric | Previous polling j7gzTt | Native hints uppcJB |
|---|---:|---:|
| Conversion p50 / p95 ms | 1.654 / 4.444 | 1.394 / 2.449 |
| GL submit p50 / p95 ms | 0.110 / 0.181 | 0.104 / 0.165 |
| Fence-to-publication p50 / p95 ms | 2.128 / 4.834 | 0.462 / 1.479 |
| Arrival-to-render p50 / p95 ms | 13.324 / 20.981 | 10.313 / 17.894 |
| A/V residual p95 ms | 31.023 | 1.821 |

Uncontrolled individual synthetic trials. Native fence maximum
publication delay increased to 66.418ms, so this is not a latency
bound or physical/gameplay synchronization qualification. Forced
runtime fallback fault coverage and repeated load/resize/teardown
qualification remain necessary before enabling by default. Native
fence experiment has not been installed over the qualified module.

Same experiment binary with native option disabled: build/display-timing-0.z6MIZz.
978 submissions/early returns, 977 published, 5 drops, zero rejects,
8/8 markers and valid lineage. Polling fence-to-publication p50/p95
2.106/2.144 ms, arrival-to-render p50/p95 11.303/19.209 ms, A/V residual
p95 18.343 ms. This checks the opt-out, not forced fault recovery.

## Native fence fault qualification (2026-12-03)

Run `bash adapters/linux-display/qualify_native_fence.sh` for all six
scenarios, or pass explicit modes (missing, error, early, export,
register, none). It builds a marked private snapshot and a private
receiver; never install the fault-injection module. The evidence gate
requires the injected mode marker, exact fallback counters, clean
producer/receiver exits, eight identities and exact frame lineage.
Faults are simulated at the relevant boundaries: unsignaled eventfd,
error callback, withholding a completed GL check, dropped exported fd,
and skipped registration. No fabricated GL success or early lease
return. These tests are not actual GPU/device-loss fault injection.

| Mode | Evidence under build | Armed | Events | Fallbacks | Submitted | Published |
|---|---|---:|---:|---:|---:|---:|
| missing | display-timing-0.7qwKUU | 1 | 0 | 1 | 953 | 952 |
| error | display-timing-0.lTJObw | 1 | 0 | 1 | 966 | 965 |
| export | display-timing-0.RRdHiC | 0 | 0 | 1 | 951 | 950 |
| register | display-timing-0.y2FRtr | 0 | 0 | 1 | 982 | 982 |
| early | display-timing-0.cCOZwU | 1 | 0 | 1 | 951 | 950 |
| none | display-timing-0.h3EMJY | 956 | 955 | 0 | 956 | 955 |

All six passed eight A/V identities and zero rejected/removed buffers.
The original early run build/display-timing-0.1D1Iaq was invalidated
by editing the shell harness during execution; preserved as a harness
failure, not counted as a capture result. Early rerun through the new
wrapper build/native-fence-suite.RE2vU0o1 passed. The initial five valid
trials ran with snapshot build/display-frame-trace.bjeyq9z1; early rerun
with snapshot build/display-frame-trace.e38jn1wn. Normal repeat median
fence-to-publication 0.473 ms (p95 1.612 ms), A/V residual p95 32.180 ms;
previous native trial 0.462 ms and 1.821 ms respectively. The wakeup
improvement repeated, but residual variation rules out a general A/V
sync improvement claim. 168 Python and 13 native tests passed.
Native option remains opt-in. Production source unchanged; installed
synchronous hash remains as above. Next stress live resolution changes
and teardown/recreation before considering promotion.

## Pending native-fence retirement and source recreation (2026-12-03)

Run `bash adapters/linux-display/qualify_native_lifecycle.sh 1280 720 4`
(or `960 540 4`). The private snapshot holds the 31st submitted output
until the source is destroyed; readiness dispatch is disabled while
held, but the watch, native fd and output lease remain owned. Real GL
completion remains authoritative. The gate requires clean retirement,
31 successful native-fd close calls per source, exact allocation and
publication counts, visible output at the requested negotiated size,
weak-reference expiration, and no sync-file count growth after the
initial source. The first cycle permits and reports at most two extra
process sync-file descriptors (observed on this NVIDIA host), not a
claim of their ownership or universal leak freedom. The close counter
checks AppBridge's own descriptors independently of driver resources.

| Geometry | Evidence under build | Cycles | Submitted | Published | Drained | Native fd closes |
|---|---|---:|---:|---:|---:|---:|
| 1280x720 | display-lifecycle.QsMcpqn1 | 4 | 124 | 120 | 4 | 124 |
| 960x540 | display-lifecycle.6cAMTrX6 | 4 | 124 | 120 | 4 | 124 |

Both passed with no rejected buffers, zero close errors or fallback,
clean producer/receiver exits, and descriptor deltas +2,0,0,0.
Earlier strict-zero gate failed (display-lifecycle.PiZjbhWF); the
follow-up diagnostic (display-lifecycle.KTYZxYwI) showed stable NVIDIA
sync-file descriptors after first use, with changing signal states.
The initial +2 is unresolved ownership, not suppressed evidence.
Intentional held-output drops are not performance measurements.
These are repeated source lifetimes at two separately negotiated
geometries, not in-place PipeWire renegotiation. The earlier GPU fixture
covers converter geometry replacement, but live format change with a
pending lease remains unqualified. 170 Python and 13 native tests pass.
No production source change, installation, push or live profile change.

## In-place native fence mode transition (2026-12-03)

`bash adapters/linux-display/qualify_native_resize.sh` uses a single
private Gamescope stream and one libobs capture source. The controller
selects only a newly created window with the fixture title and exact
Gamescope/TimingProbe WM_CLASS, then requests 1280x720 -> 960x540 ->
1280x720 using wmctrl. PID ancestry alone cannot identify the Flatpak
window (namespace PID 2); first exploratory attempt 7FTdC6Pn stopped
without resizing. Second exploration m1hBA6Ig negotiated the smaller
mode with zero rejects; old fixed-720p test returned 1 as expected at
540p, so not counted as qualification.

The private test snapshot holds one real native-fence output after
30 published frames per geometry; the real format callback drains
that output before renegotiating. The controller checks each geometry
and visible output before the next resize, and releases the single
source only after the third held output. No fabricated GL completion.
Strict run build/display-resize.62Kx0iPR: both processes exit 0,
three negotiated modes, 93 completed Vulkan submissions/early input
returns, 90 publications, three drained outputs, 93 successful fd
closes, zero close errors, rejects or fallbacks, three output
allocations/imports and one command/fence pair. 11 intentionally
induced drops, not a performance result. Evidence gate and 171 Python
/ 13 native tests pass. This qualifies same-source mode changes on
this host, not other compositors or physical A/V synchronization.
Production source and installed 2018cce remain unchanged. Native fence
path is now a candidate for explicit opt-in exposure; keep polling
available and avoid a default switch until normal application trials.

## Asynchronous Vulkan completion feasibility (2026-12-03)

`display-vulkan-async-test <exact GPU UUID without hyphens>` is a private
standalone Vulkan fixture, not linked into the installed receiver. It
queries SYNC_FD external semaphore support, submits eight actual 4 MiB
GPU fills with distinct patterns, exports each binary semaphore payload,
waits for sync_file readiness and status, then verifies the independent
completion fence before mapping and checking every word. One command
buffer, one semaphore and one fence reused after confirmed completion.
The legal -1 already-signaled sentinel is handled without polling it;
strict fixture requires at least one actual fd. On RTX 2070 SUPER UUID
f413f8650ad8c448e611fee0e57ecaa7, driver 620.73.04, features 0x3 and
compatible 0x10, 8/8 pending on immediate fence query, 8/8 real sync_file
fds, 8/8 exact readback, no sentinel. `build/vulkan-async-probe-nvidia.log`.
This establishes feasibility, not a nonblocking capture implementation.
Next separate converter submit from completion with retained input image,
producer lease and output allocation; use a sync-file hint and authoritative
fence, never return the PipeWire buffer while the Vulkan copy reads it.
Qualify drain/format-change and fallback before integration or install.
Input producer sync-file wait remains synchronous. Vulkan ON/OFF builds,
private trace snapshot and 172 Python / 13 native / 1 discovery tests pass.

## Split Vulkan conversion checkpoint (2026-12-03)

`LinearConverter::begin` records/submits the copy and retains the imported
input image. `complete(false)` checks the independent Vulkan fence without
waiting and returns an empty lease while pending; `complete(true)` is the
existing blocking collection/drain route. The caller must retain its
PipeWire buffer until collection or safe failure/drain. No second submission
while pending or while a foreign reader owns the output. A completion hint
is optional and transferred once (`>=0` owned sync-file, `-1` already
signaled, `-2` unavailable); failed export disables further semaphore
signals. The notification is not completion authority. An uncollected
converter drains before destroying its input/output allocations. Existing
`convert()` calls begin/complete synchronously, without enabling the new
semaphore. Producer implicit-fence polling remains synchronous.

Red build `build/vulkan-split-red.log`; strict real GPU fixture
`APPBRIDGE_TEST_NATIVE_FENCE=1 APPBRIDGE_TEST_VULKAN_HINTS=1` and default
no-hint fixture pass (build/vulkan-split-green.log and
build/vulkan-split-no-hint.log). Five changing frames at 1280x720/37x19,
exact RGB/opaque alpha, 3 output generations, one command/fence pair,
overlap and duplicate collection rejection, single hint transfer,
pending destructor drain, synchronous wrapper parity and borrowed fd
preservation. This does not prove actual GPU fault recovery. Vulkan
ON/OFF builds, 172 Python/13 native/1 discovery tests pass.
Existing synchronous converter + native GL hint regression:
`build/display-timing-0.26INBm`, native evidence gate pass, 8/8 markers,
930 submissions/early returns, 929 publications, 14 drops, zero rejects
or fallbacks, one output allocation/import and command/fence pair.
No asynchronous stream integration or speedup claim. Next add worker
state for pending Vulkan input lease, PipeWire sync-file watch, bounded
polling fallback and drain/renegotiation; update trace instrumentation
to preserve arrival identity across async submission. Installed pair
remains d17b3c2; no installation or push.

### Native EGL notification delivery recovery (2026-12-07)

The completed native fence is a wakeup hint, not the lease authority.
Previously a deadline could permanently disable native notifications
even when the kernel sync-file was readable but its PipeWire callback
had not been dispatched. At the existing deadline, check the actual
owned sync-file once with nonblocking poll. A readable non-error fd
recovers the notification; glClientWaitSync still authorizes completion.
No waiting on the render thread, new buffer, or changed lease lifecycle.
Missing, error/HUP and early-notification cases keep the existing
persistent polling fallback. Diagnostics distinguish deadline, io-error
and early at the completion stage (capability, export and watch
registration failure retain the previous fallback handling).

Private real-fd regression withholds only the first PipeWire IO watch
delivery via pw_loop_update_io; the kernel fence and GL sync remain
real. RED build/display-timing-0.6PelzS: one armed fence, zero events,
one fallback, 965 publications, zero rejects. GREEN
build/display-timing-0.xYZKf3: deadline recovery observed, 981 armed,
980 completed events/publications, seven drops, zero rejects/fallbacks;
all eight raw A/V identities, producer/receiver exits 0. Last submitted
copy was drained without publication. This establishes the recoverable
delivery case, not the cause of every naturally observed fallback.

The same corrected private binary passed all three adverse notification
regressions: missing (deadline) 957 publications, 14 drops; error
(io-error) 977 publications, eight drops; early 980 publications,
nine drops. Each exactly one persistent fallback, zero rejects,
all eight A/V marker identities and both exits 0. Evidence
build/native-fence-suite.1adKu8Vj and
build/display-timing-0.w9c0FK/.CWrZCm/.NB6sje.
