# Play View installation, qualification and rollback

## Historical 2026-12-02 installation

Linux workstation, OBS 32.2.0, NVIDIA 620.73.04. Installed PipeWire
audio binary was 0ac2c9b9ceace80208be9b64e0a57001790ab8b5c52b2ae52370150ef389fb47
and the qualified private binary was
83ddff3c4bda998e0534423fed4dd3ab097300a3c3c7774ebe4a519cb52c9ea8.
The former links libobs.so.0, the latter libobs.so.30; on this
host both resolve to the same OBS library. No ABI mismatch is
established. The binaries have different build IDs and compiler
provenance. The private binary derives from the pinned upstream
cc5a661e2f1037341cf92d6c990b6088876810b0, LEGACY=ON.
All three input/output/application source IDs are retained and
locale directories match exactly. The existing scenes contain
one input and one application capture source; their configurations
were not edited. Their individual physical input/app behavior
was not separately qualified in this deployment trial.

Exact deployment bundle: build/play-view-deploy.tIn9eN.
QUALIFIED-SHA256SUMS freezes all staged files.
Uninstrumented Vulkan display module:
2be4409b769ea9456217764c8a6d3fe4ac158e2be20118c10f4c6f9c112e71bd.
Frontend:
9b9b469a99adeb24ebe0aa0bf3ab51465e20a08223863825c92f11b7d038abe3.
The converter remains parallel in-progress source work; this
deployment uses the exact already-built experimental binary, not
a claim that a clean checkout contains that converter.

Private real-client trial build/play-session.rd85ddcf:
attach.log shows all three audio types registered, 2 scene items,
no duplicate or cross-scene changes, 451/464 visible frames,
265 changes, 373 audible blocks, zero invalid audio, 830 received,
8 dropped, 822 published, zero rejected. Retired 119 black frames,
zero audible blocks. No target-not-found, unknown-resource or
double-destroy messages. Both processes exited successfully and
the original game hashes and cleanup passed.

A separate Xvfb OBS GUI startup using a fresh XDG config loaded
all three staged modules and reached Startup complete (gui.log).
This verifies real frontend module loading, not a GUI click or
hardware capture under Xvfb. The real GPU capture test above
used the same staged binaries on the physical X11 session.

With OBS closed, installed both new user plugins and atomically
replaced only linux-pipewire-audio.so. Existing locale/data files
were identical and left untouched. All installed file hashes
match the qualified bundle. No live scenes, profiles or audio
routing settings changed. No push or release.

Backup: ~/.local/state/appbridge/play-view-install.kp807khv
(full original audio plugin, installation.json, qualified hashes).
To roll back, close OBS, move the two new appbridge plugin
directories out of ~/.config/obs-studio/plugins, and restore
the backed-up linux-pipewire-audio/bin/64bit/linux-pipewire-audio.so
to the matching installed path. Keep the backup.

Use:
  appbridge play --appimage ~/Desktop/osulazer.AppImage --monitor default
Then open OBS, choose a scene, Tools > Attach AppBridge Play View.
New sessions have new endpoints; automatic reattachment is not
implemented. Current game profile is separate and offline.
The actual live GUI action and gameplay synchronization remain
to be qualified; physical monitoring still requests 60 ms.

## Historical installed pair (2026-12-03)

The original PipeWire audio deployment above remains separate. With
OBS closed, the matching d17b3c2 display/frontend binaries were staged,
checked for dependencies and byte identity, then replaced. No scene,
profile, global audio or driver settings were edited.

| Plugin | Installed SHA-256 |
| --- | --- |
| appbridge-virtual-display | ed30a3c937aaa34403373ede8aee97b917c53909da3f9c911fab7e0526abfada |
| appbridge-play-view | 3bd1beb409b6d01c2b19f0a4fa8a984a9cea1c05bb23b0b90bcca03de3d11802 |

Rollback copies and old/new hashes: `build/play-native-install.F8dn4j5r`.
To undo only this update, close OBS and restore each corresponding
`appbridge-virtual-display.previous.so` and
`appbridge-play-view.previous.so` from that directory to
`~/.config/obs-studio/plugins/<plugin>/bin/64bit/<plugin>.so`.
Keep both backups; do not mix an old frontend with the new opt-in
endpoint. The CLI is already a symlink to this checkout. The subsequent
split converter checkpoint is source-only and not installed.

For a new build, follow the [adapter build](../adapters/linux-display/README.md),
use compatible libobs/Qt6/PipeWire dependencies, verify both exact
artifacts in an isolated receiver and retain previous binaries before
replacing them with OBS closed. No automatic installer or universal
distribution package is provided.

Qualification: installed display module loaded in a missing-node
negative control (114 black callbacks, exit 0). Actual native -> polling
managed-scene reuse via two original offline lazer sessions passed;
1340 native completions and 646 polling publications, zero rejected
buffers and native fallbacks. Both launchers and receiver exit 0,
original hashes pass, no cleanup errors, outer placement unchanged.
See `build/play-native-install.F8dn4j5r/reuse.log` and
[session evidence](linux-play-view-session.md). The installed frontend
matches the tested build; newest full OBS GUI startup and physical
gameplay synchronization are not qualified.

    appbridge play --appimage /path/to/osulazer.AppImage --monitor default --native-fence

Polling remains the default when the flag is absent. Select Tools >
Attach or Refresh Managed Play View. This explicit pair does not
reattach in the background.

## Historical source candidate (2026-12-07)

Use `bash scripts/stage-play-view.sh` to build a local, uninstalled
candidate from clean capture/frontend sources. It records the source
commit, checks the frontend discovery test and dynamic dependencies,
and writes a SHA256SUMS manifest. It does not close OBS, replace
plugins, change profiles, or publish anything.

Actual staged candidate: `build/play-view-candidate.IeXudW`, source
commit ef69b31. Frontend SHA-256 3bd1beb409b6d01c2b19f0a4fa8a984a9cea1c05bb23b0b90bcca03de3d11802
is identical to the installed frontend. Display SHA-256
08b6781240b37714c92e026b1ea6170e9e54c051e069c3e77c9c3af976b5bdfd
is identical to the uninstrumented display tested in the actual stock
client menu recording (native-gameplay.uCNphq). Both resolve their
dependencies; private Xvfb OBS startup loaded the two staged modules
and pinned PipeWire audio and reached Startup complete. The fresh
private configuration reported a missing initial scene collection,
no EWMH window manager and unavailable VAAPI; none prevented module
startup. This is a GUI loading smoke, not a GUI interaction or gameplay
qualification. The user's running OBS and installed hashes were
unchanged. No need to replace the identical frontend or audio module.

After closing OBS, back up the existing display binary and verify the
staged manifest before replacing only that binary. Preserve the backup
outside the plugin directory; rollback is the reverse replacement with
OBS closed. Reopen OBS and check the loaded module and real capture.
Actual stock replay selection/complete cadence remains outstanding;
do not label this bundle a release or gameplay-qualified deployment.

## Installed update (2026-12-07)

With OBS and osu! closed, replaced only appbridge-virtual-display.so
using the checksum-verified staged candidate above. Verified old and new
hashes and preserved the old binary before atomic replacement.
Installed display SHA-256:
08b6781240b37714c92e026b1ea6170e9e54c051e069c3e77c9c3af976b5bdfd.
Frontend and audio hashes unchanged. Backup and installation manifest:
~/.local/state/appbridge/display-update.13mvvx5z/.

Post-install isolated physical libobs load/missing-node control passed:
112 black callbacks, zero source dimensions, no rejected buffers or
unexpected publications (load.log in backup directory). The exact
installed binary already passed the stock-client menu recording
negative control before deployment. No live scene/profile edits,
automatic OBS restart, gameplay claim or push.

Rollback with OBS closed: restore
appbridge-virtual-display.previous.so from the backup directory to
the installed display binary path, retaining the backup. Expected old
SHA-256 ed30a3c937aaa34403373ede8aee97b917c53909da3f9c911fab7e0526abfada.
