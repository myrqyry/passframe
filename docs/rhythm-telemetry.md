# Cooperative custom ruleset telemetry (v1)

Groove Coaster and Music Diver can optionally publish native player
snapshots to AppBridge. They do not read process memory or modify the
official client. The producer is part of each standalone custom DLL.

## Use (Linux)

Run the receiver in the AppBridge checkout:

```sh
python3 telemetry.py rhythm --seconds 120
```

Launch osu!lazer with the updated custom ruleset DLL and
APPBRIDGE_RHYTHM_TELEMETRY=1 in its environment. Both processes must use
the same private XDG_RUNTIME_DIR. Telemetry is off by default. The
receiver binds appbridge-rhythm-v1.sock (mode 0600); it verifies the
runtime directory belongs to the current user, refuses existing
endpoints, and removes only its own inode on normal exit. The producer
checks that the runtime directory is absolute, private and not itself
a symlink. No TCP listener, external network, user/account identity or
filesystem paths are exported.

## Wire contract

A UTF-8 JSON object in a Unix datagram, maximum 4096 bytes. Version=1;
random session ID per drawable ruleset; source_ns is producer monotonic
time, sequence advances for each attempted snapshot, map_time_ms is
gameplay time (can rewind). Independent clocks: received_ns is receiver
observation, not presentation latency. Score, combo, accuracy and health
come from native processors. judged_count and miss_count track applied
and reverted results (including nested judgements, not necessarily top
level notes); input_mask is sampled active actions (Groove Coaster:
bit 0 Primary, bit 1 Secondary; Music Diver: bits 0–7 ScreenTop,
ScreenBottom, ScreenLeft, ScreenRight, EdgeTop, EdgeBottom, EdgeLeft,
EdgeRight). replay, paused, fever, beat, phase, kiai, has_audio,
energy, bass, mids, highs and onset describe the corresponding native
state. Fever is false for Music Diver. Audio signals describe the
ruleset's sampled visual feature timeline, not raw output PCM.
No PP, rank, physical input latency or complete per-hit event history
is inferred. A receiver must expire old state when no new snapshots
arrive. This is not the Tosu or StreamCompanion wire protocol.

At most 20 attempts per wall-clock second. Nonblocking datagram send;
missing or saturated receivers cause loss, not retries or game stalls.
Sequence gaps are permitted. Receiver validates types/ranges and keeps
bounded sequence history for 32 recent sessions, independently of
map-time rewind. Unknown fields are not forwarded. Snapshots may miss
short input transitions; precise events would need a separate protocol.
Serialization still runs on the update thread: cost not benchmarked.

## Verification (2026-11-30)

Native sender unit tests use actual Unix datagrams, missing receiver,
late receiver, opt-in and rate limit. Dedicated player fixtures verify
score, combo-related state, active input, replay flag and Kiai.
AppBridge receiver consumed real accelerated headless PlayerTestScene
Autoplay runs in separate private runtime directories:
- Groove Coaster: 6 validated datagrams, 10 judgements, score 1000000,
  no misses, 100% accuracy, masks 0/3.
- Music Diver: 5 validated datagrams, 4 judgements, score 1000000,
  no misses, 100% accuracy, masks 0/12.

Evidence under ignored build/rhythm-native-evidence. Sparse counts are
expected in accelerated headless tests; not a measured desktop rate.
AppBridge 20 Python tests and 5 CTest cases pass; Groove Coaster 91 and
Music Diver 79 normal tests pass, plus separately selected actual-player
tests. Both Release builds succeed with nine inherited dependency
advisories. No live install, OBS profile changes, official client
modification, desktop graphical run of this telemetry revision, or
publication. Browser/OBS adapter and Tosu compatibility remain future
integration work, not implemented by this receiver.
