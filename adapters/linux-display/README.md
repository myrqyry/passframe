# Native Linux virtual display adapter

**Experimental, host-qualified and locally installed on Linux workstation.**
This module binds a verified Gamescope PipeWire node serial, negotiates
BGRx linear DMA-BUF and refuses CPU-backed or unsupported buffers.
On the tested NVIDIA renderer, Vulkan converts to an OBS-supported
block-linear allocation on the matching GPU UUID. The producer buffer
is returned only after the conversion completes; a private OBS
front/back texture pair and GL completion fence protect publication.
A single reusable Vulkan output allocation, exported fd, imported OBS
texture, command buffer and completion fence are retained per appropriate
lifetime. An opt-in EGL native fence provides a wakeup hint; the GL
fence remains authoritative and polling is the fallback.

Build independently of the root project (use a compatible libobs SDK):

```sh
cmake -S adapters/linux-display -B build/linux-display-obs \
  -DCMAKE_BUILD_TYPE=Release -DAPPBRIDGE_VULKAN_PROBE=ON
cmake --build build/linux-display-obs -j2
cmake -S adapters/play-view-obs -B build/play-view-obs -DCMAKE_BUILD_TYPE=Release
cmake --build build/play-view-obs -j2
ctest --test-dir build/play-view-obs --output-on-failure
```

The Vulkan option is OFF by default. Do not deploy the no-Vulkan
build as the hybrid converter. Use the matching frontend/display pair,
compatible PipeWire audio plugin, and
[deployment instructions](../../docs/linux-play-view-deployment.md).
For actual use, see the [managed launcher](../../docs/linux-play-view-session.md).
No CPU fallback, game process injection, or global driver/display
change is performed by this path.

## Reproducible qualification

From the repository root, with a working X11/PipeWire session and
the tested dependencies/runtime already installed:

```sh
# Exact GPU pixels, geometry replacement, and split converter lease lifecycle.
build/linux-display-obs/display-vulkan-test
APPBRIDGE_TEST_NATIVE_FENCE=1 APPBRIDGE_TEST_VULKAN_HINTS=1 \
  build/linux-display-obs/display-vulkan-test
# Isolated asynchronous semaphore capability test (exact device UUID).
build/linux-display-obs/display-vulkan-async-test "$GPU_UUID_WITHOUT_HYPHENS"
# Missing-node negative control: stays black, never selects another node.
build/linux-display-obs/display-obs-test \
  "$PWD/build/linux-display-obs/appbridge-virtual-display.so" \
  18446744073709551615 --expect-missing
# Synthetic hybrid path and timing/lineage; private build snapshots only.
python3 adapters/linux-display/qualify_hybrid.py
python3 adapters/linux-display/build_frame_trace.py
# Use the printed TRACE_MODULE path:
APPBRIDGE_DISPLAY_TEST_MODULE=/path/to/TRACE_MODULE \
  PIPEWIRE_LATENCY=256/48000 bash adapters/linux-display/qualify_timing.sh 0
# Native completion faults and real mode/lifecycle changes.
bash adapters/linux-display/qualify_native_fence.sh
bash adapters/linux-display/qualify_native_lifecycle.sh 1280 720 4
bash adapters/linux-display/qualify_native_lifecycle.sh 960 540 4
# Hold an actual pending Vulkan input lease, then retire it four times.
bash adapters/linux-display/qualify_native_lifecycle.sh 1280 720 4 vulkan
bash adapters/linux-display/qualify_native_resize.sh
```

Never install trace or fault-injection snapshots. The original
`qualify.sh` direct linear-import diagnostic remains a historical
negative control on NVIDIA; it is not the current hybrid gate.
The worker submits split Vulkan conversion and uses native sync-file
wakeups by default while retaining the actual PipeWire input lease.
The independent Vulkan fence remains authoritative; early wakeups are
polled and failed notifications permanently fall back to polling.
Check retirement and notification counters using
`python3 adapters/linux-display/vulkan_worker_report.py <receiver.log>` and
`python3 adapters/linux-display/vulkan_hint_report.py <receiver.log> native`.
Use `--vulkan-hint-fault` with build_frame_trace.py for a private
registration-failure snapshot and report mode `fallback`.
For a same-binary polling baseline, rebuild the private display-av-test
receiver from display_av_test.cpp as in qualify_native_fence.sh and set
APPBRIDGE_DISPLAY_VULKAN_POLLING=1 with APPBRIDGE_DISPLAY_TEST_RECEIVER
pointing to that binary. Use report mode `polling`; unset the variable
for native notifications. No new user-facing switch is needed.
The live worker no longer uses a blocking producer-fence wait: it holds
the PipeWire buffer and uses an fd watch, verifies kernel sync-file
readiness before import, and cancels unread leases on retirement. The
standalone converter retains a synchronous wrapper. Verify the worker
with `python3 adapters/linux-display/producer_fence_report.py <receiver.log>`.
The private resize harness accepts `producer` or `vulkan` to hold
a real lease across mode transitions and teardown:
`bash adapters/linux-display/qualify_native_resize.sh producer` and
`bash adapters/linux-display/qualify_native_resize.sh vulkan`. See
[current status](../../docs/current-status.md) and
[frame lineage](../../docs/linux-play-view-frame-lineage.md).

## Historical direct-linear evidence (Linux workstation, Dec 1 2026)

- NVIDIA RTX 2070 SUPER, 615.71.09, OBS 32.0.1, PipeWire 1.0.5.
- Registry global advertisements omitted properties; binding the node
  and verifying initial full info corrected this. Later partial updates
  do not replace the identity of the bound object. No reconnect fallback.
- The Gamescope node's EnumFormat advertises BGRx and NV12, with LINEAR
  modifier 0 or shared-memory variants. GStreamer control still receives
  DMA-BUF (build/linux-display-formats.1e4LSg).
- Matching the linear modifier, variable framerate and buffer range
  negotiation allows the native source to reach streaming.
- EGL advertises twelve NVIDIA block-linear modifiers, none LINEAR.
  Both explicit linear and implicit import failed with
  glEGLImageTargetTexture2DOES GL_INVALID_OPERATION (0x502):
  build/linux-display-obs-run.Ymfm5D and .TvHq4b.
- Final repeatable gate build/linux-display-obs-run.MSwtvH: 1280x720
  BGRx linear, streaming, received=1/rejected=1/submitted=0/published=0,
  413 OBS callbacks but zero nonblack frames; OBS exit 1,
  Gamescope exit 139. **Full gate FAIL.**
- Missing-serial control build/linux-display-obs-missing.log: 101
  black callbacks, dimensions 0x0, zero received/published, clean exit 0.
- GPU fence, copy, reconnect, latency and real gameplay qualification remain
  open. The diagnostic does not change system drivers or display layout.

At that checkpoint the next step was to test a Vulkan or other GPU-native linear-to-supported-block-linear
conversion and retain a producer lease through GPU completion. If that
path is not possible, keep this direct compositor mode unavailable on
this driver; don't silently fall back to CPU copies or game injection.
Resolve the independent Gamescope shutdown crash. See
../../docs/linux-virtual-display.md for the earlier transport results.

References: OBS 32.0.1 linux-pipewire format and rendering implementation,
PipeWire 1.0.5 gstpipewiresrc allocation negotiation, and Gamescope upstream
src/pipewire.cpp for the linear capture allocation behavior. No upstream
source files are bundled by this diagnostic.


### Synchronization fault suite

Run `bash adapters/linux-display/qualify_sync_faults.sh` for all six
private negative controls. Producer failures require an expected receiver
failure and explicit lease-return evidence; completion notification faults
must preserve the actual GPU fence and all eight A/V markers. The suite
also accepts individual modes: producer-timeout, producer-error,
vk-registration, vk-missing, vk-error, vk-immediate.
Never install any instrumented fixture module.

### Optional scoped GPU frame exchange

The source registers the canonical Synapse GPU frame visitor v1,
with no link dependency. The visitor can enqueue same-context read-only
GPU copies of a completed native-size opaque SDR texture while holding
graphics ownership and a strong source reference. It cannot retain the
texture or use it as an exact tick revision. The consumer owns filter
eligibility and fallback; AppBridge retains all capture/fence ownership.
For isolated real provider/FrameBridge verification run:

```sh
bash adapters/linux-display/qualify_gpu_exchange.sh ../<peer-checkout>
```

Never install the private instrumentation snapshot. See current-status
for measured evidence and limitations.
