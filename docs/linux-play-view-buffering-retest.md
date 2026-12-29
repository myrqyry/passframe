# Post-driver-update timing and buffering experiment

2026-12-02, Linux workstation. NVIDIA 620.73.04 kernel module and userspace
now match; nvidia-smi preflight and actual OpenGL/Vulkan/OBS capture
succeed. Matching Flatpak NVIDIA runtime is installed. The audio
login-profile correction survived (no inherited PIPEWIRE_QUANTUM
in observed processes or user manager), but live graph metadata
again forced 128 samples. A PortAudio/JACK node associated with a
Veyax process was present, locked quantum, and had 28 reported
errors. This is a lead, not attribution of the global override to
that process. No other project files or processes were changed.

## Dynamic buffering with as-found graph

build/display-timing-0.5q0OfD and build/display-timing-80.zE5NYa:
both 8/8, exit 0, private route verified, zero rejected DMA-BUFs.
Requested receiver latency 256/48000; global quantum forced 128.
Source shift 82.176 ms; output shift 105.875 ms; transport bias
change 25.282 ms; residual p95 10.420/16.666 ms. Strict pair FAIL.
Median nominal audio timestamp difference changes from 12.787 to
42.107 ms; video from 32.255 to 36.294 ms. OBS logs a 21 ms dynamic
buffer increase only in baseline. Session-dependent audio timing is
therefore a candidate; these are nominal sample-clock differences,
not DAC/scanout latency or proof of a single cause.

## Fixed buffering on restored graph

After the JACK node disappeared and all Pulse streams were corked,
released clock.force-quantum to zero. Default/minimum 1024,
maximum 2048, 48 kHz, no service restart or live OBS profile edit.
The root cause of the recurring force is still unresolved.

The isolated marker receiver accepts APPBRIDGE_DISPLAY_FIXED_BUFFER_MS=64
as an opt-in experiment, using obs_reset_audio2 and reporting actual
libobs configuration. Default remains dynamic. Runner records graph
clock metadata before and after and rejects mismatched configurations
in new timing pair comparisons. These snapshots cannot establish that
no transient change occurred within a run.

build/display-timing-0.R9eUaN and build/display-timing-80.2A0IpF:
both 8/8, private route, clean exits, actual fixed 64 ms, graph metadata
unchanged with force zero. Source shift 78.714 ms; output shift
68.667 ms; transport bias change -10.461 ms. Residual p95
24.569/34.478 ms, exceeding strict 20 ms limit. Pair FAIL.
Median nominal audio differences 6.602/3.687 ms; video 32.082/39.628 ms.
The smaller between-session bias does not establish fixed buffering
as the solution: graph quantum also changed, and residual variation
remains. No production buffering policy was changed.

Next compare dynamic versus fixed under the same restored graph and
trace video ingress sequence/PTS availability, publication and OBS
render selection. Consider a same-session delay challenge to isolate
startup clock anchoring from actual transport variation. Do not
promote a universal sync offset or larger buffer from these results.
