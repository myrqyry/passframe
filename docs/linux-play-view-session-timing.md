# Continuous-session calibration

2026-12-02, Linux workstation. Compare 0 and 80 ms generated source
audio offsets within one unchanged SDL/PipeWire/libobs session.
Eight distinct identities follow the fixed balanced pattern
0,80,80,0,80,0,0,80. Each group has four nonperiodic pulses.
A continuous nominal sample clock remains active; this is not
a physical audio-device clock. Constant-delay modes are unchanged.
The interleaved mode is restricted to the isolated encoded mixed
display fixture, never the production or PCM-bus path.

Build marker-fixture as documented in linux-play-view-timing.md.
With the diagnostic trace module built as in
linux-play-view-frame-lineage.md, set DISPLAY=:0,
XDG_RUNTIME_DIR=/run/user/1000, PIPEWIRE_LATENCY=256/48000,
APPBRIDGE_DISPLAY_TEST_MODULE to its absolute path. Leave
APPBRIDGE_DISPLAY_FIXED_BUFFER_MS unset for dynamic buffering.
Run adapters/linux-display/qualify_timing.sh interleaved.
The runner retains requested schedule, module identity, graph
snapshots, private route, source/output identities and exits.
Group medians and maximum absolute residuals (nearest-rank p95
for four samples) use the existing 15/20/20/20 ms criteria.
No comparing these interleaved reports as independent constant
delay trials. Missing/duplicate identities still fail.

Actual two consecutive runs, same traced module SHA256
17320485124c31aa7a29b1a0361fbff79a8e7c0dcbe59062997cbb07757b3a7b,
NVIDIA 620.73.04, restored graph 1024-2048 samples, force zero,
dynamic OBS buffering. Both private route checks and both
producer/receiver exits passed; 8/8 video and audio identities
in each, zero rejected buffers, zero trace overflow. All 16
video markers have exact frame lineage.

| Evidence | source shift ms | output shift ms | bias change ms | group residual p95 ms | Strict |
| --- | ---: | ---: | ---: | --- | --- |
| build/display-timing-interleaved.G6Nm1l | 81.744 | 80.000 | 1.083 | 27.826 / 4.262 | FAIL |
| build/display-timing-interleaved.F3LFGX | 80.224 | 80.000 | -0.224 | 3.804 / 5.338 | PASS |

The first run's marker 7 took 60.439 ms from application
pre-swap marker to arrival of the frame actually rendered
by OBS. Subsequent arrival-to-publication 5.806 ms and
publication-to-render 2.680 ms were normal. Other marker
source-to-arrival intervals ranged 17.708-27.105 ms.
This localizes the outlier upstream of the measured
conversion stage; it does not distinguish producer
swap, compositor scheduling, PipeWire delivery, or selection
of a later frame carrying the same visual identity.
Second run source-to-arrival 16.696-29.718 ms.

Nominal audio-to-output timestamp difference remained essentially
constant inside each trial (22.917 / 1.440 ms between trials).
The between-session offset still varies; recovering the
intentional delay does not establish absolute A/V alignment.
No physical timing measurement or real gameplay claim.
Keep the failed run and do not change production offset,
buffering, or game behavior based on this diagnostic.
Next qualify a bounded production clock contract, distinguish
producer/compositor/arrival timestamps, and measure actual
gameplay and encoded A/V under contention.
