# Zako sealed virtual-display channel (experimental Windows diagnostic)

The goal is a virtual monitor selected by an unmodified game, with a
bounded GPU-texture handoff to OBS and separate application audio. Do
not conflate the monitor driver with a capture source, the source with
a low-latency game presentation surface, or GPU-only copying with zero
overhead. Linux nested-display work remains separate.

## Upstream reference and scope

ZakoVDD (MIT), revision
[abadb3ae0a802694f6095893df4c8826a5b9d0e0](https://github.com/qiin2333/zako-vdd/tree/abadb3ae0a802694f6095893df4c8826a5b9d0e0):
[control IOCTL ABI](https://github.com/qiin2333/zako-vdd/blob/abadb3ae0a802694f6095893df4c8826a5b9d0e0/Common/Include/vdd_control_ioctl.h),
[shared-frame exporter](https://github.com/qiin2333/zako-vdd/blob/abadb3ae0a802694f6095893df4c8826a5b9d0e0/ZakoVDD/Rendering/SharedFrameExporter.cpp),
and [upstream capture test](https://github.com/qiin2333/zako-vdd/blob/abadb3ae0a802694f6095893df4c8826a5b9d0e0/tools/vdd_capture_test/README.md).
Our independently implemented adapter targets only the sealed ABI v1
(query/open IOCTLs, flags 7, 128-byte metadata, bounded slots).
It does not use the legacy global named objects or perform command
IOCTLs, create displays, install drivers, trust certificates, change
system settings, or inject into any game. Driver access must already
be authorized. No driver binaries or third-party model data bundled.

`include/appbridge/vdd_channel.h` is portable and validates exact
wire lengths, protocol version, flags, handle uniqueness, slot
bounds, geometry, adapter LUID, local QPC frequency, recent producer
publication and coherent even sequence. Initially accept only
SDR DXGI RGBA8/BGRA8 UNORM, nonzero dimensions <=16384 per axis
and <=7680x4320 pixels. Conservative QPC checks require present <=
publish <= now, publish age <=2 seconds in the diagnostic; no
automatic clock offset or hardware presentation claim. The producer
can provide publish QPC as a present-time fallback. No HDR yet.

`adapters/zako/probe.cpp` is a separate Windows x64 command-line
consumer, not an OBS module. It requires explicit monitor and adapter
indices; rejects ambiguous driver devices, software adapters and
wrong LUIDs. It negotiates sealed handles for its own process, maps
metadata read-only, imports D3D11 keyed-mutex textures, checks
dimensions and format, acquires key 1 with zero timeout, rereads
metadata under the lease, copies to a private GPU texture, submits
and releases key 0, then checks GPU completion. Only S_OK means
AcquireSync ownership; WAIT_TIMEOUT drops the attempt and other
results are fatal. No CPU pixel readback, no render-thread wait in
OBS (this is a standalone process). Frame/event polling and GPU
completion query have bounded progress timeouts; synchronous driver
IOCTL execution itself is not bounded. The driver may still compute
and copy frames, and the diagnostic also incurs a GPU copy.

The generation/sequence and mode checks reject retired publications.
A second negotiation anchored by the first metadata view reduces
the race around mode changes; the pinned ABI does not return a
generation token with the duplicated handles, so this is not a proof
of handle-to-generation identity across every possible driver restart.
On suspect channel state the probe exits instead of continuing with
old textures. Real lifecycle qualification must establish safe
reopening before exposing a production capture source.

## Build and qualification

On Windows x64 with CMake and the MSVC Windows SDK, configure a new
build directory. The Windows CMake branch currently builds only the
diagnostic and portable contract test, not the Linux OBS/PCM modules.

```powershell
cmake -S . -B build-zako -A x64
cmake --build build-zako --config Release
ctest --test-dir build-zako -C Release --output-on-failure
build-zako\Release\appbridge-vdd-probe.exe --help
# Only with an already installed compatible driver and active monitor.
# Indices are Zako internal monitor index and DXGI adapter index.
build-zako\Release\appbridge-vdd-probe.exe 0 0 120
```

The example indices are not an automatic adapter/monitor selection.
Use actual installed device configuration. The tool logs counter,
slot, generation, dimensions, presentation/publication QPC and
frequency. Successful GPU-copy completion is not yet pixel parity,
OBS output, frame pacing or gameplay validation.

## Evidence — 2026-12-01

Linux workstation: native CTest 13/13, Python discovery 110/110
(including concurrent Linux-display tests), portable contract
ASan/UBSan/LSan pass. Initial regression failed to compile because
the contract was absent. MinGW GCC 13 x64 cross-build of both
Windows executables with -Wall -Wextra -Werror and static runtime
link succeeded. Actual PE32+ imports d3d11, dxgi, SetupAPI and
DeviceIoControl. Isolated Wine prefix ran the x64 contract test,
help, and rejected zero-frame and negative-index arguments; Wine
reported its existing missing syswow64 component during prefix
initialization, but these x64 checks returned expected results.
No native Windows or installed Zako driver was available, so no
sealed IOCTL negotiation, actual texture import/copy, OBS integration,
HDR, mode switch, gameplay performance or driver signing/runtime
compatibility claim is made. A real D3D11 producer/consumer
qualification including independently verified pixels and generation
retirement is the next gate. The Windows OBS source can then reuse
the exact OBS render adapter, nonblocking frame acquisition and
private completed texture ownership, with native per-app WASAPI
audio and measured QPC-to-audio timing as a separate task.

Local evidence: /tmp/appbridge-vdd-toolchain.g5l0kp/{build.log,
configure.log,wine-probe.log,build/} and
/tmp/appbridge-vdd-final-{build,python}.log. Compiler downloaded
into isolated /tmp and extracted without installing system packages.

## Independent D3D11 texture qualification fixture

The diagnostic now shares its synchronous copy transaction and
read-only metadata snapshot implementation in
`adapters/zako/shared_copy.hpp`. A scoped keyed-mutex lease releases
key 0 even if the snapshot callback throws. A failed copy or retired
epoch invalidates the output instead of leaving it advertised as
completed. The completed texture is borrowed only until the next
copy call; it is not a cross-thread immutable texture lease. This
helper still requires a dedicated immediate context owner and must
not be called from OBS's render callback.

Build the Windows targets as above, then run:

```powershell
build-zako\Release\vdd-gpu-test.exe --mapping-only
build-zako\Release\vdd-gpu-test.exe
```

The second command requires actual D3D11.1 support for read-only
NT shared handles and keyed mutexes on the selected physical
adapter (DXGI adapter 0). It uses two D3D11 devices and three
unnamed shared textures, a real read-only metadata mapping, and
an independent patterned 37x19 BGRA8/RGBA8 producer. The exact
same copy implementation as the driver diagnostic checks
acquisition, metadata identity and completion. The fixture verifies
26 changing frames per format against CPU-generated expected pixels
(readback is exclusively in the fixture), private-copy retention
after producer overwrite, busy mutex handling, duplicate rejection,
raced publication and retirement when generation changes.
This is an in-process, two-device synthetic fixture; it does not
exercise the driver's IOCTLs, cross-process handle duplication,
display mode transitions or real game presentation.

Qualification on Linux workstation: all three x64 Windows executables
cross-compile/link with MinGW GCC13 and -Wall -Wextra -Werror.
Windows metadata mapping test, portable ABI test and diagnostic
help actually execute successfully in the isolated Wine prefix.
The mapping test verifies read-only snapshot, odd-sequence rejection
without overwriting the last result, and new-generation publication.
Linux CTest 13/13 and Python discovery 110/110 pass.

Full GPU fixture attempted on the actual NVIDIA desktop (RTX 2070
SUPER) with Wine 9.0: rejected at QueryInterface IDXGIKeyedMutex
(E_NOINTERFACE, 0x80004002). Repeated with isolated local DXVK
2.6.2 x64 DLLs: VK_KHR_EXTERNAL_MEMORY_WIN32 unsupported;
CreateSharedHandle failed E_INVALIDARG (0x80070057). An exploratory
same-device attempt also failed mutex contention (not equivalent
to shared-device qualification, removed as a fixture mode).
Neither failure was bypassed by ordinary texture copying or legacy
named handles. Zero full shared-texture pixel comparisons are
qualified so far. The final native fixture remains unexecuted
beyond the mapping-only mode; actual Windows is required.
Logs /tmp/appbridge-vdd-toolchain.g5l0kp/{gpu-red,gpu-build,
gpu-final-build,gpu-wine-sealed,gpu-wine-local,gpu-dxvk-sealed,
gpu-dxvk-local,linux-final-build,linux-final-python}.log.
No live OBS or driver installation changes.
