# Play View audio interruption diagnostics

The previous recording benchmark contained a genuine audio discontinuity:
the second 200 ms tone in build/display-benchmark-record.v3FGxB/capture.mkv
had two near-silent sections of approximately 15–20 ms. This explains
the repeated raw marker identity; matching decoded marker IDs alone
does not guarantee uninterrupted audio.

The new opt-in trace captures timestamps, callback observation times,
block sizes, exact zero counts and peak levels at three points: the
SDL test producer, the OBS resampled planar source callback, and the
final OBS stereo mixer. Each trace is fixed-capacity, single-writer,
and dumped only after callbacks stop. It does not allocate, lock or log
inside the callbacks. It reports only fully silent internal blocks and
timestamp discontinuities; partial-block silence requires waveform
analysis. Callback timestamps are not physical sample-clock measurements.

Build fixture and receiver per linux-play-view-timing.md, then:

    APPBRIDGE_DISPLAY_AUDIO_TRACE=1 adapters/linux-display/benchmark.sh record
    python3 adapters/linux-display/audio_trace_report.py EVIDENCE_DIR

To exercise the diagnostic, an explicit challenge adds 48 ms of
silence in the middle of marker 2 of the synthetic fixture:

    APPBRIDGE_DISPLAY_AUDIO_TRACE=1 APPBRIDGE_DISPLAY_GAP_CHALLENGE=1 adapters/linux-display/benchmark.sh capture

The challenge must fail the strict existing marker gate. It is not a
production audio effect. Test SDL callback size can be selected from
256/512/1024 with APPBRIDGE_DISPLAY_AUDIO_SAMPLES, with 256 unchanged
as the default. This changes only the isolated synthetic workload.

## Observed evidence on Linux workstation

- build/display-benchmark-record.30XznZ and
  build/display-benchmark-capture.aO956a: both pass; no fully silent
  blocks within pulses at any stage.
- build/display-benchmark-record.xnSdCl: marker gate PASS, but trace
  detects a 20.914 ms producer callback timestamp hole during pulse 1,
  20.871 ms source timestamp hole and 640 fully silent source frames
  (longest run 512 frames = 10.667 ms). No fully silent mixer block.
  This is evidence of upstream scheduling sensitivity, not definitive
  root cause of every prior interruption. A marker-only gate can miss
  shorter dropouts. Partial-block silence is not excluded.
- build/display-benchmark-capture.MCky9U: deliberate 48 ms challenge,
  strict receiver exit 1, repeated audio ID 2. In that event the trace
  finds 2048 producer silent frames, 2176 source silent frames and
  1024 mixer silent frames (42.667/45.333/21.333 ms). Whole-block
  counts vary with block size and alignment. An unrelated natural
  producer gap during pulse 6 also appears at the source.
- build/display-benchmark-record.zpebUA: 1024-sample fixture, real
  NVENC recording, both processes exit 0. No fully silent blocks
  inside any pulse; max internal producer/source timestamp gaps
  0.049/0.023 ms. OBS still reports 40 lagged frames and 6 skipped.
  One run is insufficient to prove that more buffering fixes the
  intermittent issue; larger buffers trade responsiveness for headroom.

No game, live OBS profile, global PipeWire configuration or capture
adapter implementation was changed. Further work should repeat matched
buffer-size trials and inspect full waveforms, then qualify real game
audio under encoder and CPU contention. Never suppress repeated IDs or
claim zero dropouts merely from successful identity matching.
