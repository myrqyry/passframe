#!/usr/bin/env python3
"""Apply an opt-in draw/swap probe to the pinned framework (independent of PCM)."""
import pathlib, shutil, subprocess, sys
root=pathlib.Path(__file__).resolve().parents[1]
checkout=pathlib.Path(sys.argv[1]).resolve()
def git(*args):
    return subprocess.check_output(["git","-C",str(checkout),*args])
revision="37c3e328c8cc7a018234ec78982ea12d3712096a"
if git("rev-parse","HEAD").decode().strip()!=revision:
    raise SystemExit("Unexpected framework revision")
rel="osu.Framework/Platform/GameHost.cs"
original=git("show","HEAD:"+rel).decode()
source=original.replace("\r\n","\n")
def replace(before,after):
    global source
    if source.count(before)!=1:
        raise SystemExit("Unexpected framework source shape: "+before)
    source=source.replace(before,after)
replace("private bool didRenderFrame;", "private bool didRenderFrame;\n        private AppBridge.FrameProbe appBridgeFrameProbe;")
replace("Debug.Assert(buffer.Object != null);\n\n            try", "Debug.Assert(buffer.Object != null);\n            ulong appBridgeDraw = appBridgeFrameProbe?.Stamp() ?? 0;\n\n            try")
replace("using (drawMonitor.BeginCollecting(PerformanceCollectionType.SwapBuffer))\n                    Swap();", "ulong appBridgeSwap = appBridgeFrameProbe?.Stamp() ?? 0;\n                using (drawMonitor.BeginCollecting(PerformanceCollectionType.SwapBuffer))\n                    Swap();\n                appBridgeFrameProbe?.Publish(appBridgeDraw, appBridgeSwap);")
replace("ExecutionState = ExecutionState.Running;\n                threadRunner.Start();", "appBridgeFrameProbe = AppBridge.FrameProbe.TryOpen();\n                ExecutionState = ExecutionState.Running;\n                threadRunner.Start();")
replace("performExit(true);\n\n                    host_running_mutex.Release();", "performExit(true);\n                    appBridgeFrameProbe?.Dispose();\n                    appBridgeFrameProbe = null;\n                    host_running_mutex.Release();")
p=checkout/rel
if p.read_text() not in (original.replace("\r\n","\n"),source):
    raise SystemExit("Refusing unrelated GameHost edits")
dest=checkout/"osu.Framework/Audio/AppBridge/FrameProbe.cs"
if dest.exists() and dest.read_bytes()!=(root/"adapters/framework/FrameProbe.cs").read_bytes():
    raise SystemExit("Refusing unrelated FrameProbe edits")
p.write_bytes(source.replace("\n","\r\n" if "\r\n" in original else "\n").encode())
dest.parent.mkdir(exist_ok=True)
shutil.copyfile(root/"adapters/framework/FrameProbe.cs",dest)
print("Applied opt-in framework draw/swap timing",revision)
