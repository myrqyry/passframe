<!-- meristem-template:v1 -->
# Project

## Purpose

Passframe is an experimental, low-overhead application-to-OBS media transport project (AppBridge codebase/CLI), initially Linux/X11. It offers two complementary paths:

- **Compatibility:** pinned obs-vkcapture (GL/Vulkan DMA-BUF video) plus PipeWire application audio; no game source patch, and the graphics layer still runs inside the game process. Official ranked-client compatibility is not assumed.
- **Cooperative:** native AppBridge PCM Audio OBS source and C ABI producer library for timestamped 44.1/48 kHz interleaved stereo float PCM, one producer per named bus, with no desktop capture, extra encoding, or playback reroute. Audio is implemented/tested, including a ManagedBass DSP adapter wired into an isolated source-built osu!lazer framework for selected replay fixtures; that is research evidence, not the recommended osu! setup.

Primary direction: preserve the relationship between gameplay visuals, music, and hitsounds through OBS capture and output using the original unmodified clients and their mixed application audio. Separate music/effects capture and patched osu! frameworks are not requirements or priorities.

## Invariants

- Use original unmodified clients; the compatibility path requires no game source patch and runs capture inside the game process.
- Cooperative PCM is opt-in, one producer per named bus, and adds no desktop capture, encoding, or playback reroute.
- Do not infer physical synchronization or ranked-client compatibility from offline test results.
- Do not change live offsets automatically without qualified evidence.
- Persistent-source builds are not installed; do not claim their availability or physical A/V sync from build/source evidence alone.

## Architecture and boundaries

- AppBridge C++ core plus CLI/launcher and a C ABI producer library; OBS integration (video source, PCM audio source, frontend dock) lives under `adapters/`; public headers under `include/`; implementation under `src/`; qualification harnesses and scripts under `tests/` and `scripts/`.
- OBS is the external capture/output host; primary targets are Linux OBS plugin integration, with separate experimental paths (independent nested display, Mutter virtual monitor, NVIDIA system-wide X11, Windows Zako, Ratcast remote transport).
- Authority for current implementation/status: `README.md` and `docs/current-status.md`; dated evidence and retained failures live under `docs/`. Keep the implementation/installed-artifact/historical-experiment distinction that `docs/current-status.md` makes.

## Known-good workflows

- Build: `cmake --build build -j2` (README).
- Test: `ctest --test-dir build --output-on-failure`; Python suite: `python3 -m unittest discover -s tests -v` (README).
- Play View: `appbridge play --appimage /path/to/osulazer.AppImage --monitor default`, optional `--native-fence`; explicit pair via `Tools > Attach or Refresh Managed Play View`. See `docs/linux-play-view-session.md`, `docs/linux-play-view-obs.md`, `docs/linux-play-view-deployment.md`.
- Persistent Display/Channel are opt-in source-built sources; the older installed pair does not establish their availability.

## Verification

- CMake/CTest plus the Python unittest suite; many qualification scripts in `scripts/` and fixtures in `tests/`.
- Real menu capture and synthetic encoded filter-chain tests passed; stock replay qualification remains open (README).
- Persistent A/V has two-session native synthetic hardware qualification recorded in `docs/current-status.md`, but is not installed and has no physical A/V sync guarantee.
- Ratcast is loopback-only; long soak, real downstream consumer, production remote mode, and wire-level loss remain unqualified.
- Qualification status is revision- and evidence-specific; check `docs/current-status.md` before claiming a capability. The build/test suite was not executed during substrate initialization.

## Open structural uncertainty

- `docs/current-status.md` names source reference `5f3dd1e` (December 12/15, 2026 work), but this clone contains only `ee1fd9f` ("initial public snapshot") and that commit object is absent from local history. Treat `5f3dd1e`-referenced evidence as documented/historical rather than the current checkout until reconciled. Current tree: `ee1fd9f`.
- Persistent-source builds are documented as not installed; the older installed pair does not establish their availability.
- Native Wayland/authenticated X11 independent display, NVIDIA system-wide X11, and Windows Zako remain separate investigations with stated limits; do not generalize them to the default X11/Play View route.
- Ratcast remains loopback/unqualified for long-duration, real downstream consumer, production remote mode, and wire-level packet loss.
