# AppBridge Remote — Ratcast qualification (2026-12-11)

Experimental optional network media backend with native loopback OBS
receiver and encoded output, not a production remote capture mode. Local AppBridge remains independent of Ratcast. Synapse can
consume future certified frame revisions and transport observations; it does
not own the network session. AOO Network Audio remains independent.

## Reproduce

Use an explicitly prepared static upstream build. The tested source was
[librats/ratcast](https://github.com/librats/ratcast) at
`4564797c0d8b42c93d8189a6ea994fc00e2ed7bb` (runtime 1.0.35), submodule
librats at `6ff4809f362e56ee1f8c3c4916bde5719be30ced`.
The probe links the provided archives; it does not download or install them.

```sh
git clone --recursive https://github.com/librats/ratcast.git ratcast-source
git -C ratcast-source checkout 4564797c0d8b42c93d8189a6ea994fc00e2ed7bb
git -C ratcast-source submodule update --init --recursive
cmake -S ratcast-source -B ratcast-build -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DRATCAST_SERVER_ONLY=ON -DRATCAST_BUILD_TESTS=ON
cmake --build ratcast-build -j2
# In AppBridge, use absolute paths to the source and corresponding build:
cmake -S . -B build/ratcast -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DAPPBRIDGE_RATCAST_QUALIFICATION=ON \
  -DAPPBRIDGE_RATCAST_SOURCE=/path/to/ratcast-source \
  -DAPPBRIDGE_RATCAST_BUILD=/path/to/ratcast-build
cmake --build build/ratcast -j2
ctest --test-dir build/ratcast -R ratcast-media-loopback -V
```

Linux only; requires FFmpeg with libx264 and AAC, FFmpeg development
libraries (avformat, avcodec, avutil, swscale, swresample), and xvfb-run
in addition to the normal AppBridge build prerequisites. No dependency or target is enabled by default.
Keep the source and archives from the same prepared upstream revision.

## Evidence and boundaries

The probe transfers a bounded fixture (max 4 MiB, 188-byte packet alignment)
between two loopback nodes under a distinct test protocol. A generated
320x180 30 fps H.264 video and 48 kHz AAC tone are muxed as MPEG-TS, transferred
in ordered data chunks, compared byte-for-byte and decoded on both sides.
No public listener, discovery session, relay service or live OBS changes.
On Linux workstation: 217,704 identical bytes, 60 video frames and 95 audio blocks
with identical decoded checksums. AppBridge native suite 14/14 including
the probe; Python suite 192/192. Default configuration excludes the probe.
Upstream transport tests 346/346 (six server tests deliberately not run).

This is a finite-file transport qualification, not a live streaming source,
not proof of hardware acceleration, latency or synchronization, and not
official Ratcast room/client interoperability. It does not independently
qualify encryption or peer authorization. No install or push.

## Native OBS receiver checkpoint

The same opt-in qualification option builds a separate experimental module,
`appbridge-ratcast.so`, registering `appbridge_ratcast_loopback`.
The source defaults disabled; an explicitly supplied loopback port is
required. It only dials 127.0.0.1 using the distinct test protocol.
A 512 KiB input ring feeds worker-owned FFmpeg demux/decode. Invalid
sequence, overflow, timeout and unacceptable timestamps fail closed.
Cancellation wakes waiting readers; network teardown remains on the worker.
Supports the tested H.264 YUV420P / 48 kHz AAC path, up to 1920x1080
by policy (only 320x180 exercised). AAC frames missing individual PTS
continue from the preceding timestamp and decoded sample count.
Timestamps use a local playback anchor, not synchronized remote clocks.

```sh
ctest --test-dir build/ratcast -R '^ratcast-obs-loopback$' -V
```

RED: missing native module; first implementation reached five changing
frames and no audible mixed blocks, then stopped on an AAC frame without
individual PTS. GREEN: actual isolated libobs 32.0.1, Mesa llvmpipe,
three-second H.264/AAC fixture over UDP; 90 visible output frames,
86 changing frames, 125 audible mixed blocks. Disabled source did not
subscribe; disabling cleared the picture, re-enabling with no media and
disabling during a read completed in the measured 0 whole milliseconds
(test bound 500 ms). OBS added 170 ms of audio buffering; this is not an
A/V sync or low-latency claim. All 15 native and 192 Python tests passed,
default configure excludes Ratcast targets, ldd -r reports no unresolved
symbols. No live OBS install or restart, no push.

## Native OBS encoded output checkpoint

The experimental module also registers `appbridge_ratcast_output`, an
encoded H.264/AAC output with a required explicit local port. It binds
only 127.0.0.1 using the test protocol; no discovery, relay or external
listener. The callback attempts a bounded copy into 64 preallocated
128 KiB packet slots (8 MiB payload budget); it never waits for network
I/O or the queue lock. Queue contention, overflow or invalid packets
fail closed rather than dropping arbitrary compressed dependencies.
A worker owns Ratcast and FFmpeg MPEG-TS muxing. It waits for a subscriber
and video keyframe, preserves codec extradata, maps PTS/DTS relative to
the first keyframe, and sends aligned MPEG-TS chunks. Stop drains the
queue and retires the node; failure is logged and reported on stop.
The subsequent reliability checkpoint below adds automatic output stop
on fault. No late-subscriber/reconnect support is qualified.

The receiver now accepts full-range YUVJ420P as well as YUV420P and
honors the decoded full-range flag and BT.709 matrix in conversion.

```sh
ctest --test-dir build/ratcast -R '^ratcast-output-loopback$' -V
```

RED: actual libobs output type absent. First implementation connected but
the receiving decoder rejected OBS x264 full-range YUVJ420P (format 12).
GREEN after color-format correction: two isolated OBS32.0.1 processes
with software GL, real obs_x264 and ffmpeg_aac encoders, generated
320x180/30 fps changing color and 48 kHz stereo tone. Seven-second
sender run, 527152 transmitted bytes, zero queue drops, 177 changing
receiver frames and 252 audible mixed blocks. Both processes exited
successfully. Receiver fixture also remained green; 16/16 native and
192/192 Python tests passed. Default configuration excludes these
targets; module linkage checked without unresolved symbols. No install
or push.

This is local loopback proof only: no calibrated synchronization,
end-to-end latency measurement, full fidelity comparison, GPU codec,
LAN/WAN, peer authorization, sustained-load, or official client proof.

## Disconnect lifecycle and A/V timing checkpoint

The output worker now owns terminal OBS capture notification after
successful capture start. The stop callback requests shutdown without
joining the worker; startup/destruction joins retired workers. On a
transmission fault the worker retires the node, reports an error and
signals OBS to stop capture. RED: after the receiver disconnected the
old output remained active through the seven-second test. GREEN:
automatic OBS_OUTPUT_ERROR (-4) at 2733 ms from sender fixture start
(not disconnect-to-stop latency); 142504 bytes sent. Restarting the
same output with no subscriber, then stopping normally, passed with
zero stale bytes and cleared error state.

The two-process test now matches complementary visual codes and paired
audio frequencies with explicit marker IDs, excluding initial markers
before subscription. Raw OBS output timestamps and callback observations
are compared against sender fixture timestamps on the same host clock.

Two runs, five paired markers each (IDs 3–7), software x264/AAC and
Mesa llvmpipe, 320x180 at 30 fps:

| Run | Audio minus video output timestamp | Video observation delay | Audio observation delay |
| --- | --- | --- | --- |
| Focused | -141.95 ms | 707.58–708.03 ms | 554.64–565.31 ms |
| Full suite | -126.65 ms | 691.43–691.52 ms | 557.79–568.46 ms |

Audio leads video; variation between runs rules out assuming one
fixed correction. These are synthetic source-to-OBS-output observations,
not physical presentation, calibrated network latency, or cross-host
clock sync. Next isolate source, encoder, demux/decode and OBS mix/render
timestamp contributions before changing playback offsets. Full native
suite 17/17; disconnect/restart and timing marker tests included.

## Stage timing and optional low-latency playback checkpoint

Qualification-only traces (APPBRIDGE_RATCAST_TRACE=1) record sender raw
OBS mix, first encoded packet PTS/DTS/system DTS, decoded marker
timestamps and receiver raw OBS output. Five matching marker IDs 3–7
in each run. The timing script now measures receiver-added skew against
decoded media timestamps rather than equating total skew to transport.

| Configuration | Sender mix audio minus video | Decoded audio minus video | Receiver output audio minus video | Video observation delay |
| --- | --- | --- | --- | --- |
| Buffered baseline | -39.35 ms | -30.67 to -50.67 ms | -150.39 ms | 723.54–724.28 ms |
| Slice decode only | -49.61 ms | -30.67 ms | -108.40 ms | 669.25–669.36 ms |
| Slice + unbuffered OBS video | -30.25 ms | -30.67 ms | -72.70 ms | 632.88–632.94 ms |
| Final isolated low-latency run | -12.93 ms | -10.67 ms | -44.33 ms | 619.35–620.05 ms |

The initial trace showed most extra skew appeared after decode: video
output timestamps shifted 108.71 ms, while audio shifted -11.01 to
+8.99 ms. Slice threading removes decoder frame-thread buffering;
unbuffered OBS video avoids another video queue on already paced
frames. Both changes are opt-in via the source's **Low latency (may
skip video frames)** setting, default false. No audio offset or global
OBS setting is changed. The original buffered fixture remains intact.

Tradeoffs: applying unbuffered mode to the burst fixture reduced
changing frames to 79 (required 80), so it is not the default. A
concurrent software-GL test run exceeded the provisional 60 ms
receiver-added skew threshold (61.65 ms, 142 changing frames);
the timing test now runs serially to measure controlled-load behavior,
not concurrent-load guarantees. The final isolated run matched all five
markers, receiver-added skew 33.66 ms, 176 changing frames, 222 audible
blocks, zero sender queue drops. The same full suite retained 90 visible,
86 changing and 125 audible blocks in the original buffered fixture.
17/17 native, 192/192 Python. No claim of exact sync, hardware timing,
WAN latency or a bound under contention. Source timing still varies.

## Independent playout scheduling checkpoint

Low-latency playback now separates demux/decode from a timestamp-ordered
publisher thread. Two independently capped decoded-media queues share the
same PTS anchor, select the earliest available timestamp (video wins ties),
and publish without holding the queue lock. Eight BGRA frames (up to
approximately 63.3 MiB queued at the existing 1080p limit) and 32 stereo
audio blocks (up to 1 MiB queued) are permitted; in-flight/staging memory
is additional. When a queue fills, the decoder applies bounded-storage
backpressure; that can still delay demux of the other stream. Cancellation
polls at 5 ms intervals and joins the publisher before clearing the source;
EOF drains queued media. The existing buffered path and default setting
remain unchanged. No fixed audio timestamp offset is introduced.

The deterministic timeline test verifies independent capacities,
timestamp ordering, tie ordering, refill and peak counts. The new real
scheduled-burst test uses the existing 320x180 H.264/AAC fixture and
requires rendered/audible output plus complete video queue drain.
Two runs published 90 video frames and 142 audio blocks, queue peaks
8/17, maximum observed late publication 0 us; OBS observed 81 visible,
80 changing frames and 127 audible blocks. Idle disable and clearing
passed. This is not lossless OBS presentation: unbuffered video may
still skip frames, and the changing-frame threshold was only just met.

| Controlled-load marker run | Receiver-added skew magnitude | Total audio lead | Video observation delay |
| --- | --- | --- | --- |
| Prior isolated low-latency checkpoint | 33.66 ms | 44.33 ms | 619.35–620.05 ms |
| Scheduled first | ~7.9 ms | 18.57–38.57 ms | 612.21–613.97 ms |
| Scheduled full suite | 9.97 ms | 40.64 ms | 594.01–594.14 ms |

All five markers matched in each scheduled run. Decode trace observation
times now indicate readiness before scheduling, not publication time;
negative decode lateness means the decoded marker was ready ahead of
its target timestamp. These are separate synthetic same-host runs,
not a fixed latency guarantee. Full suite 19/19 native and 192/192
Python; original buffered fixture 90 visible/86 changing/125 audible,
sender zero queue drops, disconnect error/restart passed. No install,
push, external listener or hardware codec qualification.

## Saturated receiver cancellation and explicit restart

The publisher exposes bounded queue depth and backpressure counts at
cancellation. The new real OBS test disables an actively playing
low-latency source after burst delivery, checks video clears and audio
settles, withdraws and reannounces the sender stream, then explicitly
reenables the same source and requires fresh rendered and audible output.
The initial test already demonstrated working lifecycle behavior but
failed the new saturation evidence requirement (no cancellation counters).
With instrumentation both focused and full-suite tests verified 8/8
queued video frames, 12/32 audio blocks, 30 blocked submissions, and
29 video/46 audio publications before cancellation. Disable measured
0 whole milliseconds (test bound 500 ms); no stale video and no further
audible blocks after a 250 ms settling interval and subsequent 250 ms
observation. The restarted session drained 90 video/142 audio blocks,
with 89–90 changing OBS output frames and 141 audible blocks.

Full suite 20/20 native, 192/192 Python. Existing buffered receiver,
scheduled burst, sender disconnect/restart and five-marker timing passed.
Latest controlled-load marker run: 13.89 ms total audio lead, 16.78 ms
receiver-added skew magnitude, ~579 ms video observation delay, zero
sender queue drops. Separate runs vary; this is not a fixed latency bound.
This checkpoint verifies explicit local restart and cancellation under
queue saturation, not automatic reconnect, packet loss recovery, or
sustained CPU contention. Audio already buffered by OBS is not instantly
flushed. No install, push or external listener.

## Automatic receiver reconnection checkpoint

An explicit **Reconnect automatically (loopback only)** setting defaults
false. The receiver worker now retires the entire node, decoder, clock
and publisher before creating a new session. It clears video at the end
of each attempt and uses interruptible exponential retry backoff from
250 ms to 4 s (reset after successful playback). The lifecycle lock
protects the current Input and stop predicate; disable cancels the
current attempt and joins the worker. Non-reconnecting successful
playback retains its previous final-frame behavior.

RED: destroying the sender left a frozen final frame and no reconnect.
GREEN: send half of the real H.264/AAC fixture, verify active playback,
destroy the sender without explicit withdrawal, recreate a different
node on the same local port, and require a new subscription without
any OBS source update. Both focused and full-suite runs drained the
first partial stream (47 video/58 audio), cleared the picture, then
subscribed in 110 ms from the recreated node being available. Fresh
session drained 90 video/142 audio and reached 80 changing frames/125
audible mixed blocks. Source disable measured 0 whole ms (test bound
500 ms); a further new sender had no subscriber after 750 ms.

Full suite 21/21 native, 192/192 Python; default configuration excludes
Ratcast. Five-marker timing run observed 1.57 ms audio lead, 9.10 ms
receiver-added skew magnitude, ~592 ms video observation and zero
sender queue drops. This is one controlled-load run, not a timing
guarantee. Recovery is fresh-session receiver reconnection, not
seamless packet repair or automatic OBS sender restart. Sustained
outage, reconnect backoff timing under load, partial-frame loss,
remote authorization and interoperability remain unqualified.
Nothing installed or pushed.

## Optional sender availability checkpoint

The explicit **Keep output available after viewer leaves (one viewer)**
setting defaults false. When enabled, the already-started OBS output
keeps its encoders active after a receiver disconnects. The worker
retires the old mux and stream, resets packet numbering, and waits for
a replacement subscriber. A packet submission sequence cutoff excludes
queued packets from before the replacement subscription was observed;
the new mux starts only on a subsequent video keyframe. With no viewer
the worker consumes/discards packets rather than recording them.
Queue/mux failures remain terminal, and multiple observed simultaneous
subscribers fail closed in this experimental mode. The ordinary
stop-on-disconnect behavior remains the default.

RED: the new sequential-receiver fixture reproduced sender termination
after the first viewer left; the second viewer received no media.
GREEN: one OBS sender remained active for 11 seconds while two separate
OBS receivers joined in sequence, with a gap between them. Both
generations started on a keyframe. Focused run: 395176 bytes transmitted,
zero sender queue drops, first receiver 34 changing/40 audible blocks,
replacement 73 changing/88 audible, three fresh matched A/V markers.
Full-suite run: 401756 bytes, zero queue drops, first 35/44,
replacement 74/83, three matched fresh markers, and no marker IDs 1–3
in the replacement. Normal user stop succeeded; default disconnect
error/restart and receiver reconnect tests also passed.

Full suite 22/22 native and 192/192 Python. This qualifies sequential
single-viewer replacement with a deliberate gap, not overlapping
receivers, instant handoff, seamless packet repair, or automatic
recovery from encoder/queue/mux faults. Encoders continue using resources
while availability mode is active. No external listener, installation
or push. Latest unrelated timing fixture varied again (50.93–70.93 ms
total audio lead, about 632–633 ms video observation); it retained a
6.93 ms receiver-added skew magnitude. No timing guarantee.

## Missing media chunk recovery checkpoint

The loopback fixture deliberately omits application-level media chunk
146 while the receiver is playing, then delivers chunks 147 onward.
Existing sequence validation already discarded the damaged session and
reconnected; the initial test failed only the new diagnostic requirement.
The receiver now records expected/received sequence numbers under its
input lock and reports the gap after retiring transport callbacks. It
rechecks cancellation under that lock so late callbacks cannot overwrite
the first gap evidence or continue appending cancelled media.

Focused and full-suite runs verified expected 146 / received 147,
discarded queued media, cleared video and automatically subscribed to
a replacement sender on the same port in 90 and 80 ms respectively
after availability. The replacement drained 90 video/142 audio blocks;
80 changing frames and 126 audible blocks were observed in both runs.
Disable cancelled subsequent retries. Full suite 23/23 native and
192/192 Python. Latest timing fixture: 31.27 ms total audio lead,
0.60 ms receiver-added skew magnitude, about 595 ms video observation;
zero sender queue drops. These are separate controlled local runs.

This tests missing numbered media chunks, not IP-level packet loss,
retransmission efficacy, or uninterrupted repair. A missing final chunk
with no subsequent sequence number is not established by this fixture.
No external listener, install or push.

## NVIDIA H.264 hardware encoding checkpoint

RTX 2070 SUPER (Turing), driver 620.73.04; standalone FFmpeg NVENC
encode succeeded. The installed OBS capability probe confirms H.264
and HEVC encoding support, no AV1 encoder. An explicit
`APPBRIDGE_RATCAST_NVENC_TEST=ON` configuration enables the native OBS
hardware encoding fixture; default OFF. The OBS probe executable is
copied beside the isolated test executable, as required by obs-nvenc.

```sh
cmake -S . -B build/ratcast -DAPPBRIDGE_RATCAST_NVENC_TEST=ON
cmake --build build/ratcast
ctest --test-dir build/ratcast -R '^ratcast-output-nvenc$' -V
```

Use the previously configured Ratcast qualification build with pinned
dependencies. Requires an installed OBS NVENC module and capability probe,
compatible NVIDIA hardware/driver, and sufficient free VRAM.

RED: missing adjacent OBS probe prevented module startup; after staging
it, output start rejected NVENC because H.264 sequence headers were
not yet available. The sender now retrieves bounded codec extradata
on the worker after its first queued video keyframe, including fresh
mux generations. Next the actual NVENC stream exposed a receiver
format rejection (full-range YUVJ444P); the receiver now accepts
8-bit planar 4:4:4 in addition to existing 4:2:0, honoring full range.

GREEN: actual OBS NVENC H.264 host-frame input encoder
(`obs_nvenc_h264_soft`, hardware encoder despite the ID), p1/ull,
zero B frames/lookahead, 320x180/30 fps, 500 kbps, AAC audio, isolated
software-GL OBS processes. Focused run 524896 bytes, zero queue drops,
175 changing frames/160 audible blocks, all five timing markers,
~508 ms video observation, 35.68 ms total audio lead. Full-suite
hardware run 524896 bytes, zero queue drops, 175 changing/206 audible
blocks; marker 3 video observation 516.46 ms, total audio lead
45.28 ms and receiver-added skew magnitude 5.39 ms. The separate
software x264 fixture observed ~591 ms at marker 3. These are
separate synthetic runs, not a controlled speedup benchmark.

24/24 native tests including NVENC and 192/192 Python passed.
Hardware **encoding** only: OBS graphics and receiver decode remain
software, no GPU zero-copy, GPU decode, sustained-load, HEVC/AV1
transport or cross-machine qualification. No changes to installed
OBS, no external listener, install or push.

## NVIDIA hardware decoding checkpoint

The receiver's explicit **NVIDIA hardware decoding (NVDEC; no fallback)**
setting defaults false. Video decoder initialization checks FFmpeg's
CUDA device-context capability and creates a worker-owned CUDA context.
Its format callback accepts only CUDA frames, and decoded-frame
publication verifies the CUDA surface before transferring to host memory
with FFmpeg and copying frame properties. NV12 is accepted alongside
the existing software YUV formats. CUDA setup/format/transfer failures
fail the session rather than selecting software decoding. Audio stays
software. The GPU context and surfaces are owned by the session and
released at decoder destruction. Frame counts and successful host
transfers are reported at teardown.

The optional `APPBRIDGE_RATCAST_NVDEC_TEST=ON` (default OFF) test
requires actual CUDA frames, at least 120 transfers, equal decode and
transfer counts, rendered/audible output and the existing A/V markers.
With both NVIDIA test options enabled, the additional
`ratcast-output-nvidia-codecs` fixture uses NVENC with explicit NV12
encoder input to produce H.264 4:2:0 for NVDEC. The original NVENC-only
4:4:4 fixture is unchanged.

```sh
cmake -S . -B build/ratcast -DAPPBRIDGE_RATCAST_NVDEC_TEST=ON -DAPPBRIDGE_RATCAST_NVENC_TEST=ON
cmake --build build/ratcast
ctest --test-dir build/ratcast -R '^ratcast-output-(nvdec|nvidia-codecs)$' -V
```

Use an existing qualification build with the pinned Ratcast dependencies.
The RTX 2070 SUPER standalone CUDA decoding probe succeeded for x264
4:2:0 at 320x180, 640x360 and 1280x720. An initial standalone
NVENC-to-CUDA pipeline failed CUDA decoder creation; do not infer
universal profile/format compatibility. The actual OBS fixtures below
are the qualification evidence.

RED: the original native receiver ignored the new hardware setting
and failed the required GPU frame-count evidence. GREEN focused runs:
320x180/30 fps, software GL, real OBS encoders, loopback, five matched
markers in each run.

| Sender | CUDA frames / host transfers | OBS changing / audible blocks | Video observation |
| --- | --- | --- | --- |
| x264 | 176 / 176 | 176 / 202 | ~752 ms |
| NVENC with NV12 input | 176 / 176 | 174 / 198 | ~772 ms |

Both runs had zero sender queue drops. Total audio lead was 49.40 and
62.30 ms respectively, with receiver-added skew magnitude 18.73 and
1.70 ms. These separate runs do not establish reduced latency. CUDA
decoding is verified, but every GPU frame is downloaded before CPU
color conversion and OBS publication; no zero-copy/GPU-resident
rendering, broader format compatibility, unavailable-device runtime
test, contention or remote transport qualification. No install or push.

Full-suite run: 25/26 native tests passed; combined NVENC/NVDEC
passed again (175 CUDA frames/transfers, 175 changing/193 audible,
~793 ms video observation). The x264-to-NVDEC fixture stopped early
after the sender reported one dropped packet and a generic terminal
queue/mux/subscriber error. The receiver drained 67 CUDA frames
successfully; no CUDA transfer failure was observed. Exact sender
drop cause is unresolved (try-lock contention is one candidate).
A separate repeat of that same test passed with 176/176 CUDA frames
and transfers, 176 changing/205 audible, zero queue drops, ~800 ms
video observation. This repeat does not erase the full-suite failure.
192/192 Python tests passed; default configuration still excludes
Ratcast. Next prioritize deterministic sender queue diagnostics and
contention handling before claiming sustained-load reliability.

## Sender packet queue reliability checkpoint

The previous sender used a try-lock around its bounded queue and
treated any lock contention as a terminal drop, even with free
capacity. OBS32.0.1 source confirms the encoded A/V interleaver
serializes this output's callbacks under its interleaver mutex.
The sender now uses a preallocated single-producer/single-consumer
ring with acquire/release slot publication and 64 slots of 128 KiB
(8 MiB payload), no queue mutex, allocation or condition-variable
notification in the producer path. A close gate lets an in-flight
producer finish publishing before normal shutdown drains the queue.
The worker polls at 1 ms intervals when empty; this adds polling
overhead and is not a hard realtime wakeup guarantee.

Actual full queue or unexpected concurrent producer remains terminal.
The first failure reason is retained and exposed in the OBS error
and log, distinguishing invalid packets, queue full, concurrent
producer, viewer disconnect, transport and mux failures. The existing
disconnect regression now requires the specific viewer-disconnected
error. This removes the false-overflow mechanism; the precise cause
of the earlier isolated sender drop was not proven retroactively.

RED: the deterministic queue contract test could not compile before
the new queue implementation. GREEN: independent read/write slots,
true capacity, FIFO, rejection of a concurrent producer, close during
an active write, rejection after close, and 200000 ordered cross-thread
handoffs. ASan/UBSan passed this focused test. TSan could not initialize
on this host (unexpected memory mapping, exit 66); no TSan pass claimed.

Both focused NVIDIA decode fixtures passed with zero sender drops.
The subsequent full suite passed 27/27 native, including x264-to-NVDEC
(176 CUDA frames/transfers, 176 changing/225 audible) and NVENC-to-NVDEC
(175 CUDA frames/transfers, 175 changing/219 audible), both with zero
queue drops. 192/192 Python passed. This is controlled-load evidence,
not a sustained-load or actual network loss qualification. No changes
to installed OBS, no install or push.

## CUDA-to-OpenGL decoded-frame exchange qualification

Renderloom/Synapse's existing scoped GPU frame ABI is byte-identical
to AppBridge's local-display snapshot. It lends a completed opaque SDR
RGBA texture within the provider's OBS graphics context, not a raw
decoder surface or an external-queue lease. Neither the ABI nor
Renderloom needs to change for this qualification.

An opt-in `APPBRIDGE_RATCAST_CUDA_GL_TEST=ON` target (default OFF)
uses the real NVIDIA desktop GL device in a hidden standalone SDL
context; CUDA headers and driver library are required only for this
test. It creates an FFmpeg CUDA decoder on the GL-associated device,
registers R8/RG8 textures, copies the actual decoded NV12 planes from
device memory to the mapped CUDA arrays respecting the source pitches,
then unmaps before a GLSL shader produces an RGBA8 texture. The
candidate copy/conversion path does not download video to the host.
The qualification oracle separately downloads each decoded frame and
reads back GL textures to compare all plane bytes and RGBA channels.
The shader/reference comparison uses the same nearest-neighbor
chroma sampling and limited-range matrix formulas; it is not an
independent proof of OBS color-management fidelity.

```sh
cmake -S . -B build/ratcast -DAPPBRIDGE_RATCAST_CUDA_GL_TEST=ON
cmake --build build/ratcast
ctest --test-dir build/ratcast -R '^ratcast-cuda-gl$' -V
```

Use the pinned Ratcast qualification configuration and the actual
NVIDIA desktop display, not software Xvfb. RED: missing qualification
implementation. GREEN: RTX 2070 SUPER, NVIDIA 620.73.04, two short
H.264 fixtures, 30 decoded frames each:

| Fixture | Exact NV12 planes | Maximum RGBA channel error | Mean CUDA copy operation |
| --- | --- | --- | --- |
| 320x180/30 fps, SMPTE170M limited | 60/60 | 1/255 | 590.02 us |
| 1920x1080/60 fps, BT.709 limited | 60/60 | 1/255 | 430.74 us |

The measured operation includes CUDA context push/pop, stream
synchronization, map, plane copies and unmap, but not the GLSL draw
or oracle readback. These finite fixtures are not sustained FPS or
end-to-end latency measurements. CUDA map/unmap and synchronization
can block: do not move these calls into an OBS render callback.
The probe has its own GL context and does not publish an OBS source
texture, run Ratcast transport, or exercise concurrent Synapse
consumers. Actual Ratcast receiver still uses the existing host
transfer path. No zero-copy claim: device-to-device copies occur.

Next qualify asynchronous worker-owned GL exchange or supported
external-memory/fence interop, explicit device/context ownership,
bounded retirement and completed-texture publication into OBS, then
reuse the existing scoped Synapse provider contract. No dependency
on a mandatory runtime. Keep the currently qualified CPU publication
and independent ordinary local capture paths intact.

Full suite 28/28 native and 192/192 Python passed. The two graphics
fixtures repeated exact 120/120 plane comparisons and maximum channel
error 1/255; mean CUDA copy operations were 672.51 and 538.82 us.
All existing encoded output fixtures recorded zero sender queue drops.
No changes to the installed OBS, no install or push.

## Shared graphics-context handoff checkpoint

The standalone CUDA/GL probe now also runs a 1080p60-encoded
30-frame fixture with two shared NVIDIA GL contexts. The worker
owns decode, CUDA map/copy/unmap/synchronization and color conversion.
It copies the completed RGBA image into one of three shared texture
slots, inserts a producer completion fence, flushes and publishes the
slot using release/acquire ownership. The consumer checks the fence
with zero timeout, copies the completed image to its own texture,
inserts and flushes a retirement fence, and returns the slot. Only
the worker polls retirement and reuses slots. No CUDA call or explicit
blocking fence wait is performed by the consumer path. GL driver calls
themselves are not guaranteed wait-free.

Test oracle only: a host reference is generated on the worker, and
the consumer reads back its own copied texture after releasing the
slot. Every pixel channel must differ by at most 2/255. The candidate
path transfers no decoded pixels through host memory and uses GPU
copies, not zero-copy. Startup deliberately holds the consumer until
all three slots are ready (the first timed-delay attempt did not
actually exercise backpressure). Focused run: 30 published/consumed/
retired frames, 10 worker backpressure polls, 1 pending producer fence
poll, maximum zero-timeout fence poll 4.80 us. This is not a sustained
60 fps test, a render-loop timing bound, or a cancellation test.

This is still isolated SDL/GL, not a Ratcast source or actual OBS
publication. Next boundary: an isolated libobs NVIDIA EGL fixture
using the current EGL context/share group and public OBS texture
APIs, with device/format checks, explicit retirement, cancellation
and no worker wait in rendering. Validate actual source rendering and
the existing Synapse scoped visitor before enabling a GPU source mode.
No private libobs hooks, mandatory runtime, or change to the existing
Ratcast receiver's host-transfer behavior.

Full suite 28/28 native and 192/192 Python passed. Shared fixture
repeated 30/30 publications and retirements, 10 backpressure polls,
1 pending-fence poll, maximum observed zero-timeout poll 5.05 us.
All existing sender fixtures recorded zero queue drops. No install
or push.

## Isolated libobs NVIDIA EGL publication checkpoint

The qualified Ratcast module was installed in the OBS user plugin
directory and its actual installed file passed the existing two-process
loopback fixture (525460 bytes, zero queue drops, 176 changing frames,
181 audible blocks, five matched timing markers). All 15 previous local
commits were pushed to origin/main at 5ffe530; the installed binary
remains the host-transfer receiver, not the graphics qualification probe.

The existing opt-in CUDA/GL fixture now also runs with real libobs
on the NVIDIA X11 EGL display. It obtains the current EGL display,
context and config while holding OBS graphics ownership, creates a
separate shared worker context, and allocates three RGBA slot textures
through public gs_texture_create. The worker writes their shared
OpenGL objects after its CUDA-plane conversion and publishes the same
completion/retirement fence protocol. The consumer acquires OBS graphics
ownership, polls readiness with zero timeout, copies through
gs_copy_texture into an OBS-owned texture, and retires each slot after
flushing a GPU fence. The oracle stages/maps the consumer copy only
for pixel correctness; it is not part of the candidate publication path.
Textures are destroyed under OBS graphics ownership after worker join.

RED: the new OBS-mode fixture was rejected before implementation.
GREEN: actual isolated libobs NVIDIA EGL fixture transferred and
retired 30/30 1080p frames, all channels within 2/255, three slots
saturated, one pending producer fence poll, maximum observed
zero-timeout fence poll 5.16 us. Candidate host transfers zero.
This does not yet implement source video_render, source lifecycle,
cancellation, Synapse visitor publication or full Ratcast GPU
playback. Graphics ownership acquisition and GL driver calls are not
hard realtime bounded. No private libobs hooks, live OBS profile
changes, or new runtime dependency on Renderloom.

Full suite 28/28 native and 192/192 Python passed. The isolated libobs
fixture repeated 30/30 frames and retirements, two worker backpressure
polls and four pending producer fence polls; maximum observed
zero-timeout poll 5.47 us. All sender fixtures recorded zero queue drops.
This new checkpoint changes qualification tests and documentation only;
the previously installed module remains byte-identical.

## OBS source rendering and Synapse publication checkpoint

Added reusable `adapters/ratcast/gpu_publication.hpp` for a source-owned
OBS RGBA texture. The caller must already own the matching SDR OBS
graphics context and have verified producer completion before copying.
The component does not acquire a graphics context during publication
or rendering, wait for CUDA, retain decoder surfaces or lend a worker
slot. Publication and raw rendering share one context; a scoped
Synapse v1 visitor can borrow the source-owned texture only with that
context current and no effect bound. Width/height queries are atomic;
the lifetime sequence increases across clear/republish. Clearing
invalidates the provider and releases the front texture under graphics
ownership. The source destructor enters graphics for cleanup.

The opt-in NVIDIA libobs fixture registers a private synchronous OBS
video source using this component. For each of 30 fenced 1080p frames,
it copies the completed worker texture into the source publication,
retires the worker slot, invokes obs_source_video_render into a
texrender, and invokes the existing proc-handler-discovered Synapse
visitor. The oracle stages/maps the rendered output and a visitor
copy separately and requires both to be byte-identical to the
published texture; the existing CPU reference tolerance remains 2/255.
No host transfers in the candidate publication/render/visitor path.

RED: missing publication component prevented fixture compilation.
GREEN focused run: 30 rendered, 30 exact visitor matches, all 30
worker slots retired, 22 backpressure polls, two pending producer
fence polls, maximum observed zero-timeout poll 4.91 us.
Borrow rejected before publication, after clear, outside graphics,
and for a visitor returning rejection.

This is a real isolated libobs source callback, not yet the installed
Ratcast source. Its test driver manually consumes worker slots; it
does not establish source tick scheduling, A/V clock alignment,
cancellation during full queues, real-time 60 fps or actual downstream
Renderloom plugin behavior. Existing Synapse ABI is unchanged.

Integration boundary: the existing Ratcast source is asynchronous
video/audio. Prefer a separate opt-in synchronous-video GPU source
rather than silently replacing that source's presentation semantics.
Reuse demux/decoder and audio clock; use bounded GPU slots with PTS,
a source tick readiness/retirement path, and worker-owned cancellation.
Never join a worker that needs graphics while holding OBS graphics.
No changes to the installed module or remote listener.

Full suite 28/28 native and 192/192 Python passed. The source
fixture repeated 30/30 rendered frames and byte-identical visitor
copies, 30 retirements, maximum zero-timeout poll 6.42 us. Wrong
ABI, invalid dimensions and out-of-context clear were rejected;
clear followed by republish produced sequence 31, not a reset.
All sender fixtures recorded zero queue drops. Installed Ratcast
module and Renderloom ABI remained byte-identical. No install/push.

## Actual Ratcast GPU receiver checkpoint

The optional build flag `APPBRIDGE_RATCAST_GPU_SOURCE=ON` (default OFF)
adds the distinct synchronous video/audio source **AppBridge Ratcast GPU
(Loopback experiment)** (`appbridge_ratcast_gpu_loopback`). The existing
asynchronous source and its host-transfer NVDEC setting remain available.
The GPU source is disabled by default and explicitly connects to a local
sender port. It requires NVIDIA GL/EGL, OpenGL 4.3 texture-copy capability
or GL_ARB_copy_image, a single matching CUDA device, and 8-bit H.264
NV12 output (4:2:0, even dimensions at most 1920x1080). Other formats and
GPU initialization failures do not silently fall back. Its optional
reconnect setting reuses the existing transport session machinery;
GPU-specific reconnect has not yet been separately qualified.

```sh
cmake -S . -B build/ratcast -DAPPBRIDGE_RATCAST_GPU_SOURCE=ON
cmake --build build/ratcast
ctest --test-dir build/ratcast -R '^ratcast-(obs|output)-gpu' -V
```

Use the pinned Ratcast qualification configuration. The GPU mode adds
direct CUDA/EGL/GL linkage only when selected. A separate Ratcast build
with the GPU flag OFF compiled and had no direct CUDA/EGL/GL dependency.
The ordinary default build still excludes Ratcast entirely.

The GPU receiver creates an EGL context sharing OBS textures before
starting its decode worker. The worker uses its own context and the
matching FFmpeg CUDA device, copies decoded NV12 planes into registered
GPU textures, converts to RGBA with a shader and publishes one of eight
timestamped RGBA slots. The slot payload cap is about 63.3 MiB at
1080p, excluding decoder surfaces, plane textures and OBS front
texture. Source tick uses try-lock and zero-timeout producer-fence
polls, copies a due frame to the source-owned OBS texture and flushes
a retirement fence. The worker retires/reuses slots; it never enters
the OBS graphics context. The source exposes the same scoped Synapse
visitor, with monotonically increasing publication sequence across
disable/re-enable. Audio still uses the existing timestamp-ordered
publisher and common media anchor. Worker GPU waits remain possible,
especially cleanup; the source's GL calls and update/join are not
hard realtime bounded. No video host transfers in the GPU path;
GPU-to-GPU copies still occur.

RED: GPU source absent in the actual transport cancellation fixture.
GREEN: preencoded 3-second burst, active cancellation with eight pending
video slots and new stream after re-enable. Focused repeat: first session
25 submitted / 17 published / 18 blocked, 26 CUDA decoded / zero host
transfers. Black output and unavailable Synapse visitor observed within
160 ms of disable request (the update call itself returned immediately;
do not confuse that with actual cleanup latency). Fresh session
90 decoded, submitted and published, 90 changing frames / 141 audible
blocks, zero host transfers; source visitor sequence advanced from
17 to 107. No stale video or settled audio after cancellation.

Native OBS encoder-to-GPU receiver fixtures, 320x180/30 fps:

| Sender | CUDA frames / published | Host transfers | Queue drops | Changing / audible blocks | Marker observation / total audio lead |
| --- | --- | --- | --- | --- | --- |
| x264 | 177 / 177 | 0 | 0 | 177 / 184 | ~816 ms / 41.79 ms |
| NVENC NV12 | 175 / 175 | 0 | 0 | 175 / 205 | ~853 ms / 61.57 ms |

Both matched five audiovisual markers. The native NVENC fixture
initially exposed the overly strict core-GL-version check: OBS uses
a 3.3 context with the necessary extension on this driver. Checking
the actual copy-image extension fixed it. These observations are
synthetic same-host measurements and do not establish latency
improvement, exact sync or sustained 1080p60 transport. Prior 1080p
pixel oracle covered the isolated graphics and source fixtures, not
this new runtime converter. No full-range/color-management equivalence,
hardware-unavailable runtime, sustained contention, GPU reconnect or
actual downstream Renderloom plugin qualification claimed.

The installed module remains the previously validated host-transfer
version at 5ffe530. This checkpoint is not installed or pushed.
Still loopback-only; official Ratcast client interoperability and
authorized cross-machine transport are separate work.

Full suite 31/31 native and 192/192 Python passed. Both GPU
encoder fixtures repeated all 175/177 CUDA frames published and
zero decoded-frame host transfers or sender queue drops. Full-suite
marker video observation was ~892 ms (NVENC) and ~943 ms (x264),
with 53.31/30.15 ms total audio lead respectively. Cancellation
repeated saturated 28 submitted/20 published, new session 90/90,
visitor sequence 20 to 110 and black output after 163 ms. These
separate runs reinforce that eliminating host transfers does not
by itself resolve the existing startup/buffering latency. The GPU
module has no unresolved dynamic symbols on this host.

## Optional OBS sender controls checkpoint

`APPBRIDGE_RATCAST_FRONTEND=ON` (default OFF) builds a separate
`appbridge-ratcast-controls.so` Qt6/frontend module. The transport
module remains independent of Qt and the frontend API. The frontend
registers **Tools → AppBridge Ratcast sender** and opens a modeless
dialog only on request, rather than forcing a dock or starting an
output on load. The sender panel owns its own H.264/AAC encoders and
native Ratcast output. It does not reconfigure or control OBS's
ordinary streaming/recording outputs or persist a profile setting.

```sh
cmake -S . -B build/ratcast -DAPPBRIDGE_RATCAST_FRONTEND=ON
cmake --build build/ratcast
ctest --test-dir build/ratcast -R '^ratcast-output-panel' -V
```

Use the pinned Ratcast qualification configuration. The frontend and
transport modules must both be available in the OBS user plugin
directory to use the dialog in OBS. The panel explicitly sends program
video and the selected OBS audio mix to 127.0.0.1 only. Select a fixed
port (default 49321), registered x264 or NVENC H.264 encoder, bitrate
250–6000 kbps, audio track 1–6 (AAC 96 kbps), and optional sequential
viewer availability. Start requires even output dimensions no larger
than 1920x1080 and 48 kHz stereo. Encoder input prefers NV12 for GPU
receiver compatibility. Settings lock while active, and a 250 ms GUI
timer reports activity, transmitted bytes, dropped packets and terminal
error text. Closing the dialog hides it without stopping an active
sender; explicit Stop or OBS exit retires the owned output. Start
and shutdown use libobs's synchronous creation/retirement mechanisms;
no hard UI response bound claimed. Controls are session-local; no
automatic persistence or source insertion.

RED: frontend module absent in CMake. GREEN: the real SenderPanel
widget was exercised in a separate Qt/libobs process using actual
Start/Stop buttons, real encoder creation, the existing seven-second
native Ratcast sender-to-receiver fixture and same-panel restart.
Both tested encoders locked settings while active, unlocked them on
stop, reported zero packet drops and restarted with zero stale bytes.
Focused runs: x264 522264 bytes, 175 changing frames / 217 audible
blocks; NVENC 527716 bytes, 175 changing / 178 audible. Both matched
five A/V markers and passed the existing receiver-added skew budget.
The NVIDIA panel test is conditional on the NVENC test build flag.
The frontend module compiled and resolved its dynamic dependencies.
These are actual widget/transport tests, not a real OBS menu-click
or app-exit integration test; only track 1 and 320x180 playback were
exercised. No external listener, live profile edit, install or push.

Full suite 33/33 native and 192/192 Python passed. Repeated panel
tests: x264 525084 bytes, 176 changing/199 audible; NVENC 528468
bytes, 175 changing/206 audible; zero sender queue drops in both.
Default build still excludes Ratcast; the transport module has no
direct Qt or frontend dependency. The actual desktop menu/exit,
GUI-specific failure display, audio tracks 2–6, higher-resolution
or sustained-load use remain unqualified.

## Full OBS desktop sender lifecycle checkpoint

An explicit `APPBRIDGE_RATCAST_DESKTOP_TEST=ON` (default OFF, requires
the frontend option) adds a test-only fixture module and CTest
`ratcast-desktop`. The fixture is staged along with the transport and
controls modules in a newly created isolated XDG configuration. It
launches the actual installed OBS desktop binary on a private Xvfb
display with software GL, a minimal profile and no imported capture
devices, scenes, streaming credentials or live OBS settings. The test
fixture drives the real Tools QAction and actual dialog buttons, not
a mocked frontend. It is never installed in the ordinary user profile.

```sh
cmake -S . -B build/ratcast -DAPPBRIDGE_RATCAST_FRONTEND=ON -DAPPBRIDGE_RATCAST_DESKTOP_TEST=ON
cmake --build build/ratcast
ctest --test-dir build/ratcast -R '^ratcast-desktop$' -V
```

Focused run on OBS 32.2.0: the action opened the dialog, started the
independent native output, hid/reopened the dialog while the output
stayed active, stopped and restarted without stale bytes, and closed
the OBS main window with the sender active. The exit event occurred,
the application exited successfully, and the loopback TCP/UDP port
could be rebound afterwards. An additional regression reserves the
fixture's own TCP port before clicking Start. RED: startup was correctly
rejected and settings unlocked, but the dialog did not receive the
worker's specific startup failure. GREEN: output start now preserves
the session's static failure reason across shutdown in libobs last
error. The occupied-port test displays "Ratcast node startup failed";
releasing the port permits a successful start and the complete exit
lifecycle. This is a transport startup diagnostic, not a dedicated
port-conflict classifier. Focused full-app run completed in 3.52 s.

This fixture verifies the real desktop menu and ownership lifecycle,
not received audio/video content in that app; the independent native
widget transport tests cover actual encoded media. No install, push,
live profile changes or external listener.

Full suite 34/34 native and 192/192 Python passed. The full
desktop fixture repeated all lifecycle and occupied-port checks
in 3.30 s. Existing native sender tests reported zero queue drops.
No unresolved dynamic symbols in the transport module.

## GPU receiver automatic reconnection checkpoint

Added `ratcast-obs-gpu-reconnect` under the existing explicit GPU
source build option. This is a real Ratcast transport test with the
NVIDIA EGL/NVDEC synchronous source on the desktop GPU. The sender
delivers a partial 320x180 H.264/AAC fixture, is destroyed without an
explicit stream withdrawal during playback, and is replaced by a new
node on the same loopback port. The receiver settings are unchanged
during recovery. The test requires black output, rejection by the
Synapse visitor, stable video and quiet settled audio during the
outage, resumed audio/video, advancing source-lifetime publication
sequence, and no redial after disabling. It also requires all 90
replacement video frames published with zero decoded-frame host
transfers.

The existing receiver recovery path passed without production
changes. Focused run: 47/47 partial-session GPU frames published,
90/90 replacement frames published; zero host transfers in either.
Resubscription 633 ms after replacement availability, 80 changing
OBS frames and 125 audible blocks observed by the recovery threshold,
visitor sequence 6 to at least 127, no stale texture or settled
audio during outage, no subscription after disable. The last
partial-session frames can drain before clearing; this is not an
instant-disconnect blanking guarantee. GPU-specific recovery from
missing chunks, long outages, higher-resolution sustained use and
cross-machine transport remain unqualified.

Full suite: 35/35 native, including a second GPU reconnect run
(623 ms resubscription, 90/90 publication, zero host transfers,
sequence 6 to at least 127). All encoded sender fixtures logged zero
queue drops. Python: 192/192 passed using ordinary /tmp. An initial
Python run with TMPDIR on the Windows drive failed 4 tests and errored
on 7 because the filesystem permissions and path lengths did not
satisfy existing Linux runtime-directory/socket requirements. Those
failures disappeared when restoring the normal test environment;
no permission checks were relaxed. Linux root has about 189 MiB
free; heavy qualification build/cache/log files remain on the
Windows drive. No install or push.

## 1080p60 native GPU transport checkpoint

The optional `APPBRIDGE_RATCAST_HD_TEST=ON` adds a 20-second
1080p60 fixture when both GPU source and NVENC qualification
are enabled. Both isolated libobs processes use the actual NVIDIA
desktop graphics device. The sender injects 1200 synthetic BGRA
frames and 48 kHz stereo tone samples, requests 4500 kbps H.264
NVENC with NV12 input, and sends via ordinary loopback Ratcast.
The receiver uses NVDEC and the GPU source's existing texture
handoff. Raw mixed-output callbacks measure changed video and
whole-block audio energy in one-second bins; the first and last
seconds are excluded from the 16-second steady-state comparison.
The existing 320x180 fixture retains its midpoint audio check.

```sh
cmake -S . -B build/ratcast -DAPPBRIDGE_RATCAST_QUALIFICATION=ON -DAPPBRIDGE_RATCAST_GPU_SOURCE=ON -DAPPBRIDGE_RATCAST_NVENC_TEST=ON -DAPPBRIDGE_RATCAST_HD_TEST=ON
cmake --build build/ratcast
ctest --test-dir build/ratcast -R '^ratcast-output-gpu-hd$' -V
```

Use an existing pinned Ratcast qualification build and a real NVIDIA
desktop display. The first run published 1134/1134 CUDA-decoded
frames with no host transfers, and observed 960 changing frames
over 16 seconds, but failed the audible-block check (607 midpoint
samples above threshold). A midpoint is not a reliable measure
of a tone's audibility; the strengthened HD oracle measures the
entire block's RMS and also requires per-second audio coverage.
The second run passed: 11,497,516 bytes, zero sender queue drops,
1134 decoded/published/observed changing video frames, zero
decoded-frame host transfers, 886 audible mixed blocks. Across
16 steady-state seconds, 960 changing frames (minimum 59 in any
one-second bin) and 750 audible blocks (minimum 46). All five
A/V markers matched; observed video delay 691–695 ms, audio lead
16.27 ms. This is controlled same-host synthetic streaming,
not a lossless frame-identity proof or long-duration soak. The
sender injects host BGRA and the raw video measurement reads
back the final OBS mix; only decoded-frame host transfers are
zero. GPU slot backpressure is expected from decoder lookahead;
the run counted 1116 blocked submissions and 69.24 ms maximum
publication lateness, so it is not a hard realtime guarantee.
No production code change or install/push.

Full suite 36/36 native and 192/192 Python passed. The HD fixture
repeated 1134/1134 decoded/published/observed changing frames,
zero host transfers, 11,497,328 bytes, zero sender queue drops,
886 audible blocks total; 960 changing frames and 750 audible
blocks over the 16-second steady window (minimum 60 video and
46 audio per bin). Five matched markers showed approximately
611 ms video observation delay and 1.72 ms audio lead.
Maximum publication lateness 37.35 ms in the full run. This
does not establish fixed end-to-end latency or long-soak reliability.
The Linux root filesystem had only about 119 MiB available after
the suite; heavy test artifacts remain on the Windows drive.

## Next implementation boundary

Keep network transport opt-in, separate from ordinary capture. Extend the loopback receiver with measured A/V timing and deterministic
queue-saturation, loss, reconnect, timestamp-discontinuity and teardown tests.
Extend fault coverage to sender saturation, concurrent stop, sustained outage and packet loss;
reduce the remaining sender/receiver timing error, qualify frame pacing
under realistic contention and measure clock drift before remote clock
qualification. Require explicit peer identity/authorization, then
official client interoperability and hardware performance. No render or realtime audio callback may wait for
network I/O. Do not substitute compressed network media for the local
uncompressed path. Do not open LAN/WAN listeners implicitly.
