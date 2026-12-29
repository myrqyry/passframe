# Linux Play View: matched synthetic frame submission benchmark

Same OpenGL marker fixture, 1280x720 window, NVIDIA RTX 2070 SUPER
renderer, 8 ms intentional pacing sleep and a nine-second bounded
CPU-side swap trace. Native condition uses the same Flatpak runtime
without Gamescope; the other three use the Radeon Gamescope SDL
compositor. Capture and recording conditions both use 720p60 NV12
GPU conversion and a small diagnostic BGRA callback. Recording
adds explicit obs_nvenc_h264_tex H.264 and AAC muxing, no fallback.
This is not a physical scanout, input lag, saturated GPU workload,
actual game FPS, or general overhead guarantee.

Build fixture/receiver using commands in linux-play-view-timing.md.
From the active X11 desktop run adapters/linux-display/benchmark.sh
with native, nested, capture, and record, separately. The benchmark
holds a private fixture lock, snapshots binaries, uses a private audio
sink and no live OBS profile. It retains output even when a gate fails.
GPU telemetry is whole-device, whole-run 500 ms nvidia-smi sampling;
desktop activity is not removed. No GPU clocks or system permissions
were changed. Nsight Systems 2025.1.3 is installed and a trivial
unprivileged trace generated a report; CPU perf_event and GPU hardware
metric sampling are blocked by permissions. No useful application GPU
timeline has yet been captured in Nsight.

## Measured (Linux workstation, 2026-12-01)

| Condition | Swap samples | Interval p50/p95/p99 ms | Swap p99 ms | Intervals >16.7 ms | Gate |
|---|---:|---|---:|---:|---|
| Native | 1084 | 8.173/8.270/15.119 | 7.032 | 1 | PASS |
| Nested | 1092 | 8.178/8.252/10.272 | 1.855 | 2 | PASS |
| Capture | 1083 | 8.183/8.258/14.373 | 6.300 | 4 | FAIL |
| Record | 1082 | 8.208/8.338/12.984 | 4.250 | 2 | FAIL |

Evidence:
- build/display-benchmark-native.939Wla
- build/display-benchmark-nested.RwMWy5
- build/display-benchmark-capture.jQffOA: 993 visible/1004 callback
  video frames, eight video marker IDs, audio ID 6 repeated after
  approximately 142 ms. 17 lagged frames of 1020 total, no skipped.
- build/display-benchmark-record.v3FGxB: 1021 visible/1039 callback
  video frames, audio ID 2 repeated after approximately 128 ms.
  NVENC actual H.264 1280x720/AAC 48 kHz recording 17.017 seconds,
  9,625,476 bytes; muxer 1022 frames, zero output-reported drops,
  five skipped frames and 33 lagged frames in OBS aggregate counters.
  Encoder telemetry max 12%, whole-run GPU utilization median 42%.
  Both capture conditions had zero rejected DMA-BUFs; receiver exit 1
  because of repeated raw audio marker identity.
- Independent decoded-file check retained in decoded-markers.json:
  use recording_sync.ffprobe/validate_audio_clock/audio_events and
  video_events on ffmpeg-decoded RGB frames scaled to 320x240 to
  match the original normalized marker positions. 1020 decoded
  frames, 816128 audio samples; decoded A/V IDs 8/8, monotonic video
  PTS and continuous audio frame PTS. Median decoded audio-minus-video
  4.458 ms; transport residual p95 30.543 ms. Raw-to-file strict
  qualification cannot pass with repeated raw IDs. Do not interpret
  decoder agreement as exact sync or proof that raw duplicate markers
  were only decoder artifacts.

The single matched series suggests little effect on this lightweight,
sleep-paced producer's median cadence. It does not establish
repeatability, cost under GPU saturation, or actual game/input latency.
Investigate short audio interruptions/marker splits and OBS lag before
promoting the capture/record conditions. Preserve all failed evidence.

## Two-consumer scoped exchange, 2026-12-07

Private same-binary fallback/shared/shared/fallback series. Two production
FrameCapture instances, one AppBridge source, 180 paired calls at 30 Hz
per run, alternating consumer call order. Calls execute serially in the
private receiver while OBS capture and producer run concurrently.
Native-size 720p surfaces, same delayed mapping and sampled pixel queries
in all runs. Fallback disables only visitor discovery in the private
snapshot; shared uses the real provider. Counts and wall times are
recorded, not GPU execution times. All four runs returned both visible
consumer snapshots for 179/180 calls each (first stage not yet mapped),
six observed content changes each, 8/8 A/V markers, zero rejects,
both processes exit 0. Each shared run accepted exactly 360 visits;
fallback zero. No extra source capture session, no encoder in this series.

| Run | Combined tick p50/p95/p99/max ms | Published | Input drops |
|---|---:|---:|---:|
| Fallback 1 | 1.265 / 3.647 / 11.091 / 12.475 | 922 | 18 |
| Shared 1 | 0.856 / 1.767 / 8.403 / 39.122 | 973 | 13 |
| Shared 2 | 0.836 / 12.782 / 44.137 / 92.104 | 964 | 13 |
| Fallback 2 | 0.903 / 1.527 / 3.388 / 3.976 | 986 | 6 |

Both matched medians were lower with borrowing, but tail latency was
not reliably improved; second shared run includes a 92 ms outlier.
No attribution of stalls to a specific GPU, driver, host scheduler or
readback mechanism. Do not claim deadline safety or general speedup.
Evidence (local): build/gpu-fanout.l1t21f (same binary hashes), and
build/display-timing-0.PAYkud, .kcSlZf, .uL6MYc, .0USc0i
(each has gpu-fanout.json). Reproduce:
`bash adapters/linux-display/qualify_gpu_fanout.sh ../<peer-checkout>`.
Do not install the private instrumentation binary.

### Private component timing, 2026-12-07

Reproduce with `APPBRIDGE_PROFILE_FRAMEBRIDGE=1 bash
adapters/linux-display/qualify_gpu_fanout.sh ../<peer-checkout> shared fallback`
(single shell command). The script snapshots FrameCapture with narrowly
scoped monotonic CPU wall-time timers; it does not edit the peer or
installed module. Each call logs after leaving graphics ownership. Times
are elapsed intervals, including scheduling; they are not GPU timestamps.
Both runs: same instrumented provider/receiver hashes, 360 calls, 179/180
visible snapshots per consumer, six content changes each, eight A/V
markers, zero rejects and both processes exit zero. 360 accepted visits
shared versus zero fallback. Evidence: build/gpu-fanout.NgExLn and
build/display-timing-0.rkGgge (shared), .gPyRvY (fallback).

| Per-call component | Shared median / max ms | Fallback median / max ms |
|---|---:|---:|
| Total | 0.426 / 3.405 | 0.571 / 25.618 |
| Graphics ownership acquisition | 0.014 / 2.853 | 0.016 / 25.170 |
| Stage map | 0.002 / 0.008 | 0.003 / 0.027 |
| CPU copy (includes pixel mutex) | 0.321 / 1.756 | 0.395 / 2.103 |
| Source draw | 0 / 0 | 0.070 / 1.304 |
| Stage enqueue | 0.020 / 1.996 | 0.029 / 0.556 |

Graphics acquisition dominates the three slowest calls in each run.
The old 92 ms outlier did not recur, so its cause is not established.
Combined p50 0.893 shared versus 1.174 fallback; p95 2.894 versus
3.486; maximum 4.957 versus 29.645. Do not infer a reliable tail
improvement from this pair given the earlier four-run variation.
Producer-side historical traces also show large graphics wait and GL
submit wall-time maxima in both modes. No attribution to an individual
lock holder, GPU driver or OS scheduling event. CPU copy is the largest
median component; mapping was short in these runs, not guaranteed
nonblocking in general. Next opportunity is bound graphics-context
contention and reduce duplicated readback work without changing source
semantics or letting worker threads block the render path.

### Concurrent pixel readers and bounded snapshot publication

Compared FrameBridge 3a1da17 to 8ad4243 on the actual AppBridge
provider in shared mode, two native-size captures at 30 Hz and a
30 Hz query lane per instance. Each query copies the full RGBA
buffer, computes full-frame mean RGB and compares full-frame MAE
against a fixed black reference. No extra consumer GPU draw in
either case. Both runs used the private component profiler; old copy
span included reader mutex and new copy span excludes the short
ownership handoff. Separate receiver binaries; no claim of identical
host load. The two reader loops each perform 180 attempts.

| Measurement | Previous mutex buffer | Bounded snapshots |
|---|---:|---:|
| Combined capture median ms | 1.356 | 1.043 |
| Combined capture p95 ms | 4.070 | 3.120 |
| Combined capture max ms | 4.997 | 5.428 |
| Per-call total median ms | 0.499 | 0.507 |
| Per-call copy span p95 ms | 1.445 | 0.688 |
| Reader query aggregate wall seconds | 0.737 | 1.015 |
| Successful query sequences | 357 | 356 |
| Invalid query sequences | 0 | 0 |
| AppBridge published frames | 980 | 965 |
| Input drops | 10 | 11 |

Both runs have 360 actual accepted visits, 179/180 visible snapshots
per consumer, six content changes each, eight A/V markers, zero
rejected inputs and both exits zero. Evidence:
build/display-timing-0.ALmbmf and .Vs6u9Q;
build/gpu-fanout.LmfKED and .tugcr0 (binary hashes).
New snapshots remove the full-scan mutex from capture; they trade
CPU memory and potentially reader throughput for bounded lifetime.
This pair shows lower combined median and p95 but not a reliable
improvement in worst case or query wall time. The graphics lock and
GPU map can still stall; no physical latency or zero-overhead claim.

Reproduce against a local FrameBridge checkout with
`APPBRIDGE_PROFILE_READERS=1 APPBRIDGE_PROFILE_FRAMEBRIDGE=1 bash adapters/linux-display/qualify_gpu_fanout.sh ../<peer-checkout> shared`.
For baseline export 3a1da17's src tree into a private temporary
directory and pass that directory instead. No installed plugin changes.
