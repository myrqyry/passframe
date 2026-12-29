# Independent Linux Play View

> This page records the initial independent-window qualification. For the current installed offline launcher, use [managed Play View](linux-play-view-session.md) and [current status](current-status.md).

Experimental windowed Gamescope backend. The game is presented through
Gamescope's SDL window, not through an OBS projector or OBS render callback.
The same virtual display is independently captured through PipeWire and the
experimental Vulkan/OBS conversion source. This is not a system-wide
monitor: games must launch within the compositor.

## Qualification

After building the experimental Vulkan-enabled native OBS diagnostic,
from an active X11 session with Python Xlib and matching Flatpak runtimes:

    python3 adapters/linux-display/play_view.py qualify

The fixture snapshots the OBS receiver and module, runs a disposable vkcube
in an isolated Gamescope window, verifies its unique per-run SDL application
identifier and actual GPU identities, then samples the client pixmap
before, during, and after the independent OBS receiver. The observer
requests automatic XComposite redirection of only that identified test
window, released on disconnect. Diagnostic readback is not part of the
production play path and makes this unsuitable as a latency benchmark.
A name alone is insufficient: the installed window class is
gamescope-brokey, and SDL3's application identifier differs from its title.
No global compositor or window manager settings are changed.

## Observed on Linux workstation (Dec 1, 2026)

- build/play-view-sdl.ny6LSX: actual 1280x720 desktop window, OBS
  393 nonblack / 374 changes, but producer exit 124 (timeout).
- build/play-view-qualified.hv3za8xh: producer clean exit, window
  detection failed (incorrect class assumption).
- build/play-view-window-id.MOfSpw: actual WM_CLASS
  gamescope-brokey/org.appbridge.PlayViewProbe, title gamescope.
  SDL_APP_ID plus legacy SDL_VIDEO_X11_WMCLASS enables a run-specific class.
- build/play-view-qualified.yeo5z2u7: unique window detected and closed,
  producer exit 0, but pixmap observation failed because XComposite
  naming requires redirected, visible window storage.
- build/play-view-qualified.9pavkmya/report.json: full gate PASS.
  AMD compositor, NVIDIA vkcube and NVIDIA OBS, nominal 144 Hz mode.
  Window before: 11/11 nonblack, 10 changes; during: 50/50, 49 changes;
  after: 11/11, 10 changes. OBS 393/404 nonblack, 372 changes.
  395 received, 5 dropped, 390 submitted and returned, 389 published,
  no rejected or removed buffers. OBS and producer exit 0; window closed.

Native launch command construction is available separately:

    python3 adapters/linux-display/play_view.py launch --width 1280 --height 720 --refresh 144 -- /path/to/game

This requires a native Gamescope executable, which is not presently installed
on Linux workstation. The restricted Flatpak test runner is not a general game
launcher; do not silently run arbitrary host games within it. Native launch
has not been runtime-qualified. No application is modified.

Remaining: native launch on this host, actual keyboard/mouse/gamepad
delivery, unmodified game and mixed audio, OBS-off/on frame pacing and
physical input/presentation latency, repeatability and encoder load. The
observed nominal virtual refresh is not physical scanout or actual FPS.
The independent window continuing to update is not proof of zero lag.
All-NVIDIA Gamescope teardown failure remains unresolved.

Documentation consulted via Context7:
- https://github.com/libsdl-org/sdlwiki/blob/main/SDL3/SDL_HINT_APP_ID.md
- https://github.com/libsdl-org/sdlwiki/blob/main/SDL3/README-migration.md
- https://xorg.freedesktop.org/archive/current/doc/man/man3/Xcomposite.3.xhtml
- https://xorg.freedesktop.org/archive/current/doc/libX11/libX11/libX11.html
