# Retest after host audio quantum correction

2026-12-02, Linux workstation: the previous host trials inadvertently ran with
a global forced 128-sample graph quantum at 48 kHz. The user's existing
desktop HDMI configuration specified a 1024-sample floor and default,
2048 maximum. The live forced quantum was released and the obsolete
login environment variable suppressed at the user profile boundary.
A short silent HDMI playback test observed the device ERR counter
increase from 104 to 105 at 128 samples; no new errors at 1024 or 2048.
No system service restart or change to physical output routing.
Host repair evidence is outside the repo in the user's state directory
audio-quantum-repair.bIwjW1.

## Fixture correction

With the corrected graph, SDL may deliver four 256-sample callbacks in
a burst. Using callback arrival time to independently generate samples
for each block makes repeated or missing phases of the synthetic tone.
The first three post-repair trials failed marker qualification despite
the receiver seeing audible data. This is not evidence that the host
repair failed. It exposes a synthetic generator defect.

Use a nominal sample clock anchored to the first callback for the
display-only, non-PCM-bus calibration fixture. Advance by the actual
number of generated samples, not by wall-clock arrival. Preserve the
observed callback timestamp separately. This is not a hardware
playback clock, and contiguous generated timestamps are true by
construction, not proof of lossless transport. Round marker phase
sample indices to the nearest sample to avoid sub-nanosecond
conversion truncation. Regression tests include bursty and late
callback observations and variable block sizes.

## Runtime evidence

- build/display-benchmark-capture.9eYJlH,
  build/display-benchmark-record.lQBD1f, and
  build/display-benchmark-record.BamPxs: before fixture correction,
  after host correction; marker receiver fails. Capture run shows
  recurring approximately 16 ms callback timestamp holes and
  approximately 5.3 ms overlaps consistent with batched callbacks.
- build/display-benchmark-capture.DsN9VX: corrected fixture, 256
  requested SDL samples, both processes exit 0, ordered audio and video
  IDs 1..8, no fully silent blocks within any pulse at any traced stage.
  Source max internal timestamp gap 0.047 ms. OBS 14 lagged / 1020
  total, no skipped frames; zero rejected DMA-BUFs.
- build/display-benchmark-record.qO3KKO: same fixture and actual
  NVENC 720p60 H.264/AAC recording. Both processes exit 0; ordered
  audio/video IDs 1..8, zero fully silent internal blocks. Source
  max internal timestamp gap 1.530 ms. OBS 29 lagged frames and
  5 skipped; muxer reports 1022 frames, no output-reported drops.
  Decoded file has 1020 video frames, 816128 audio samples,
  continuous audio PTS and eight matched identities. Central 180 ms
  of each identified tone has no 5 ms RMS bins below .003.
  Decoded-file audio-minus-video median -23.25 ms; additional
  raw-to-file delta max 17.322493 ms passes existing 18 ms criterion.
  Transport residual p95 remains 48.248 ms and does not meet the
  previous strict 20 ms calibration tolerance. These benchmark
  runs did not collect the timing runner's private route snapshots,
  so the strict timing pair gate was not established.

All measurements are synthetic and use a private audio sink.
No production audio adapter changed. Graph force-quantum remained
zero after recording. Do not infer actual game latency or perfect
HDMI playback from private sink results. Preserve the earlier
failures and do not apply a universal A/V offset. Next measure
timestamp provenance and presentation selection under corrected
graph settings; repeat a deliberate source-delay challenge, then
qualify actual unmodified gameplay and physical monitoring.
