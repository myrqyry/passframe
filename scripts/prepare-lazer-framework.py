#!/usr/bin/env python3
"""Apply the opt-in adapter to the exact inspected upstream checkout."""
import pathlib, subprocess, sys, shutil
root=pathlib.Path(__file__).resolve().parents[1]
checkout=pathlib.Path(sys.argv[1]).resolve()
expected="37c3e328c8cc7a018234ec78982ea12d3712096a"
def git(*args):
    return subprocess.check_output(["git","-C",str(checkout),*args])
if git("rev-parse","HEAD").decode().strip()!=expected:
    raise SystemExit("Unexpected framework revision")
relative="osu.Framework/Audio/Mixing/Bass/BassAudioMixer.cs"
path=checkout/relative
# Generate from pinned original, not from already-patched file.
original=git("show",f"HEAD:{relative}").decode()
newline="\r\n" if "\r\n" in original else "\n"
source=original.replace("\r\n","\n")
def replace(before,after):
    global source
    if source.count(before)!=1: raise SystemExit("Unexpected source shape: "+before)
    source=source.replace(before,after)
replace("private readonly AudioManager? manager;", """private readonly AudioManager? manager;
        private readonly AppBridge.MixerTapController? appBridge;""")
replace("this.manager = manager;\n            EnqueueAction(createMixer);", """this.manager = manager;
            string? mapping = Environment.GetEnvironmentVariable("APPBRIDGE_BASS_MIXERS");
            if (!string.IsNullOrEmpty(mapping))
                appBridge = new AppBridge.MixerTapController(identifier, mapping, Console.WriteLine);
            EnqueueAction(createMixer);""")
replace("protected override void UpdateState()\n        {", """protected override void UpdateState()
        {
            appBridge?.Tick(Handle);""")
replace("if (Handle != 0)\n                ManagedBass.Bass.StreamFree(Handle);", """if (Handle != 0)
            {
                appBridge?.BeforeMixerFree();
                bool freed = ManagedBass.Bass.StreamFree(Handle);
                if (freed || ManagedBass.Bass.LastError == Errors.Handle)
                    appBridge?.AfterMixerFree();
            }""")
replace("ManagedBass.Bass.ChannelPlay(Handle);", """appBridge?.Tick(Handle);
            ManagedBass.Bass.ChannelPlay(Handle);""")
replace("ManagedBass.Bass.StreamFree(Handle);\n                Handle = 0;", """appBridge?.BeforeMixerFree();
                bool freed = ManagedBass.Bass.StreamFree(Handle);
                if (freed || ManagedBass.Bass.LastError == Errors.Handle)
                    appBridge?.AfterMixerFree();
                Handle = 0;""")
generated=source.replace("\n",newline).encode()
if path.read_text() not in (original.replace("\r\n","\n"),source):
    raise SystemExit("Refusing to overwrite unrelated framework modifications")
path.write_bytes(generated)
dest=checkout/"osu.Framework/Audio/AppBridge"
dest.mkdir(exist_ok=True)
for name in ("BassTap.cs","MixerTapController.cs"):
    shutil.copyfile(root/"adapters/bass"/name,dest/name)
print("Applied opt-in mixer integration", expected)
