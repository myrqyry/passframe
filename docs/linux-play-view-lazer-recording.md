# Original osu!lazer hardware recording qualification

> Historical recording/replay evidence; see [current status](current-status.md) and [deployment](linux-play-view-deployment.md) for the latest installed modules. The original strict recording/gameplay gate results remain unchanged.

2026-12-02, Linux workstation, NVIDIA 620.73.04, restored 48 kHz PipeWire
graph with 1024-2048 sample range and no forced quantum. Original
Desktop/osulazer.AppImage, offline extraction and fresh profile.
No game input automation, no original profile changes, no injection.

Build display-av-test as in linux-play-view-timing.md. Set
APPBRIDGE_DISPLAY_AUDIO=1, APPBRIDGE_DISPLAY_RECORD_GAME=1,
DISPLAY=:0, XDG_RUNTIME_DIR=/run/user/1000 and optionally
APPBRIDGE_DISPLAY_TEST_MODULE to a known test module. Run
adapters/linux-display/qualify_lazer.sh /path/to/osulazer.AppImage.
The receiver uses explicit obs_nvenc_h264_tex, 720p60 NV12 and AAC
48 kHz stereo; no fallback. The file is independently decoded
and checked for visible changing frames, audible finite samples,
continuous audio PTS, strictly increasing video PTS, duration
overlap and encoder success. Failed upstream gates remain failures,
but the runner preserves downstream recording evidence.

First trial build/play-view-original-lazer.rbLoYe: original hashes,
GPU identities, window, startup and lifecycle pass. OBS 719/741
nonblack callbacks, 285 changes; 591/594 audible blocks, no invalid
or reversed audio blocks, overlap 11966 ms. NVENC recording decodes
720/720 visible frames, 679 changing frame pairs, 575488 samples
per channel, 562 audible blocks, continuous audio clock and
monotonic video timestamps. Muxer reports 721 frames, zero drops.
Strict overall gate FAIL: Gamescope advertised 6.94 ms and then
16.67 ms refresh cycles. OBS 44 lagged frames and 12 skipped.
50 of 704 received buffers dropped, no rejected buffers.

Repeat build/play-view-original-lazer.NiRJP6 with explicit
Gamescope -r 144 -o 144: all startup, GPU, refresh, route, audio
and recording gates PASS. Only advertised cycle 6.94 ms.
AMD compositor, NVIDIA game and OBS. OBS 721/741 nonblack,
419 changes; 586/591 audible blocks; no invalid/reversed audio,
11996 ms overlap. 734 received, 21 dropped, 713 submitted,
712 published, 713 returned, zero rejected/removed. Trace overflow
zero. Decoded 720/720 visible frames and 710 changing pairs;
575488 stereo sample frames and 562 audible blocks; continuous
audio clock, monotonic video timestamps, 11.968 s track overlap.
Muxer 722 frames, no reported drops. OBS still reports 30 lagged
and 5 skipped frames. Both compositor and receiver exit zero;
game timeout 124 by design. Original hashes match. The refresh
setting is a diagnostic launcher change only, not a claim of
physical 144 Hz scanout or measured game frame rate.

This qualifies unmodified game startup/menu recording, not actual
gameplay, absolute sync, input latency, lossless audio, or zero
overhead. Track overlap and continuous PTS do not prove event
alignment. Production install/launcher integration still pending.
