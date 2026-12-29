# Mixed audio with Linux virtual-display video

Opt-in isolated qualification using the existing PipeWire sink capture
module and the experimental AppBridge virtual-display source in one
libobs instance. This does not require game hooks or altered game code.
The temporary null sink is silent on the physical desktop and is removed
after the test. This is not a production audio routing configuration.

Build the existing Vulkan display receiver/module and PipeWire audio
dependency first. On the tested installation, build the separate A/V
receiver without touching the other display development branch:

    mkdir -p build/display-av
    c++ -std=c++17 -O2 -Wall -Wextra -Werror -I/usr/local/include/obs -Iinclude adapters/linux-display/display_av_test.cpp -L/usr/local/lib -lobs -lX11 -pthread -o build/display-av/display-av-test

    APPBRIDGE_DISPLAY_AUDIO=1 adapters/linux-display/qualify_lazer.sh /path/to/osulazer.AppImage

The opt-in gate requires the existing video/startup checks, the exact
private sink and an osu! playback stream with no unrelated streams on
that sink at the routing snapshot, at least 20 audible mixed output
blocks, finite samples, increasing audio timestamps, and at least 500 ms
overlap of visible video and audible audio timestamp spans. It does not
claim that matching in-game audio/visual events are aligned. The original
video-only qualification remains the default.

## Measured result

Linux workstation, build/play-view-original-lazer.qTqNEi: original offline
osu!lazer startup/first-run profile, AMD Gamescope, NVIDIA game and OBS,
1280x720 nominal 144 Hz virtual mode, 60 FPS OBS output.

- 693/703 visible video frames, 343 changes; 689 received, 5 dropped,
  684 submitted and returned, 683 published, zero rejected/removed.
- 561/562 audible 48 kHz stereo raw OBS audio blocks, no invalid samples
  or non-increasing audio timestamps. Timestamp spans overlap 11,533 ms.
- Private sink input was ALSA plug-in [osu!], binary osu!, ALSA Playback.
- OBS and compositor exit 0, game fixture timeout 124, original hashes
  match, window/startup gates pass. No actual gameplay or encoded output
  tested. No measurement of physical audio latency, drift or hit timing.
- The route check is a snapshot, not continuous stream ownership proof.

Next: independent gameplay fixture and event-correlated A/V timing,
physical playback routing, matched OBS-off/on frame pacing and encoder
load. Do not infer zero latency or exact sync from simultaneous delivery.
