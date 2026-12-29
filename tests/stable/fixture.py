#!/usr/bin/env python3
"""Build an original MP3-backed stable fixture using the shared replay generator."""
import argparse
import hashlib
import importlib.util
from pathlib import Path
import subprocess
import sys
import zipfile

def generate(path,pattern):
    spec=importlib.util.spec_from_file_location("fixture_generator",Path(__file__).resolve().parents[1]/"lazer-gameplay/fixtures.py")
    module=importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    old=module.generate(path,1 if pattern=="rolls" else 3 if pattern=="holds" else 0,"dense" if pattern=="rolls" else "basic" if pattern in ("sliders","holds") else pattern).encode()
    subprocess.run(["ffmpeg","-hide_banner","-loglevel","error","-y","-i",str(path/"tone.wav"),"-c:a","libmp3lame","-b:a","128k",str(path/"tone.mp3")],check=True)
    beatmap=(path/"probe.osu").read_bytes().replace(b"tone.wav",b"tone.mp3").replace(b"AppBridge Gameplay Probe",b"AppBridge Stable Replay")
    if pattern=="dense":beatmap=beatmap.replace(b"AppBridge Stable Replay",b"AppBridge Stable Dense Replay")
    if pattern=="sliders":
        from stable_patterns import slider_objects
        beatmap=beatmap.split(b"[HitObjects]")[0].replace(b"AppBridge Stable Replay",b"AppBridge Stable Sliders").replace(b"Standard probe",b"Slider edge probe")
        beatmap+=("[HitObjects]\n"+"\n".join(slider_objects())+"\n").encode()
    if pattern=="holds":
        from stable_patterns import hold_objects
        beatmap=beatmap.split(b"[HitObjects]")[0].replace(b"AppBridge Stable Replay",b"AppBridge Stable Holds").replace(b"Version: mania probe",b"Version: Hold head probe")
        beatmap+=("[HitObjects]\n"+"\n".join(hold_objects())+"\n").encode()
    if pattern=="rolls":
        from stable_patterns import roll_objects
        beatmap=beatmap.split(b"[HitObjects]")[0].replace(b"AppBridge Stable Replay",b"AppBridge Stable Rolls").replace(b"Version: taiko dense probe",b"Version: Drumroll probe")
        beatmap+=("[HitObjects]\n"+"\n".join(roll_objects())+"\n").encode()
    new=hashlib.md5(beatmap).hexdigest().encode()
    (path/"probe.osu").write_bytes(beatmap)
    replay=(path/"probe.osr").read_bytes()
    if replay.count(old)!=1:raise ValueError("Unexpected replay hash")
    if pattern in ("sliders","holds","rolls"):
        # Native Auto only; original circle replays do not represent sustained objects.
        (path/"probe.osr").unlink()
    else:(path/"probe.osr").write_bytes(replay.replace(old,new))
    with zipfile.ZipFile(path/"probe.osz","w",zipfile.ZIP_DEFLATED) as z:
        for name in ("probe.osu","tone.mp3","normal-hitnormal.wav","soft-hitnormal.wav","marker.wav")+(("taiko-normal-hitnormal.wav",) if pattern=="rolls" else ()):z.write(path/name,name)
    return new.decode()

if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("path",type=Path)
    p.add_argument("--pattern",choices=("basic","dense","sliders","holds","rolls"),default="basic")
    a=p.parse_args();print("Stable synthetic fixture:",generate(a.path,a.pattern))
