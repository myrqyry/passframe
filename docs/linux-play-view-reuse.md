# Reusable Play View scene and monitoring option

2026-12-02, Linux workstation, OBS 32.2 and NVIDIA 620.73.04.

New explicit Tools action: Attach or Refresh Managed Play View.
The existing Attach AppBridge Play View action remains unchanged.
The managed action creates a nested scene called AppBridge Managed
Play View, marked by private settings, containing the exact private
video and audio inputs. On a new session it refreshes only that pair,
after verifying the previous pair, ownership, retired video width,
and absence of direct child filters. The outer scene item survives
with placement, filters and layout intact. The helper refuses a
name conflict, modified child membership, a still-active endpoint,
or use from a different scene without the managed scene item.
The managed nested scene is shared OBS state if manually referenced
elsewhere. Treat its children as managed inputs; direct child mixer
or transform edits are not carried forward. Existing direct attached
pairs are not silently migrated. No background auto-reconnect or
arbitrary scene deletion is performed.

The launcher accepts --monitor-latency-ms 20..300 (integer),
with --monitor. Default remains 60 ms. An explicit 30 ms request
is experimental; no host quantum change is made.

Runtime qualification:
- build/play-view-reuse.slQxhq: two actual offline original lazer
  sessions, same OBS receiver, endpoint changed, same outer scene
  item and position 23,37; first and second video source initialized.
- build/play-view-reuse-media.SSaUUj: stronger two-session test
  with real installed video/audio binaries, both active six-second
  media windows passed. First 359 visible, 190 changes, 281 audible;
  second 359 visible, 216 changes, 281 audible; zero invalid audio.
  First received 1110/dropped17/published1093; second
  received656/dropped12/published644; zero rejected both.
  Same outer item and position; duplicate check passed after refresh.
  No double-destroy, target-not-found or unknown-resource errors.
  Both original hashes/cleanup pass. Graph metadata identical and
  default sink unchanged, no forced quantum. Both monitor routes
  verified. 60 vs 30 ms requests produce observed loopback quantum
  960 vs 480, physical HDMI driver remains 1024/48000, loopback
  sampled ERR zero in both. HDMI ERR 10 observed in both active
  snapshots, including earlier startup; cannot attribute to reduced
  request or infer acoustic latency/dropout-free operation.
  Actual gameplay and input latency remain unqualified.

Usage:
  appbridge play --appimage ~/Desktop/osulazer.AppImage --monitor default
  appbridge play --appimage ~/Desktop/osulazer.AppImage --monitor default --monitor-latency-ms 30
Select a scene and Tools > Attach or Refresh Managed Play View.
On later sessions repeat the same action in the same scene.

## Native fence selection (2026-12-03)

The endpoint and managed ownership metadata now include the explicit
native-fence selection. Existing two-line records and legacy ownership
tags default to polling. An existing same-session source with a
different selection is a conflict, not a live edit. A fresh retired
session can be refreshed with a different mode; the outer item survives.
Actual native -> polling test passed on the installed display module
(1340 and 646 publications; zero rejects; native fallbacks zero).
See [deployment](linux-play-view-deployment.md). The --native-fence flag
does not change the requested audio monitoring latency.
