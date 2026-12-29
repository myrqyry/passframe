#!/usr/bin/env python3
"""Generate original, entirely offline four-ruleset replay test material."""
import argparse
import hashlib
import lzma
import math
from pathlib import Path
import struct
import sys
import wave
import zipfile

def string(value):
    b=value.encode("utf-8")
    n=len(b)
    prefix=bytearray(b"\x0b")
    while n>=128:
        prefix.append((n&127)|128)
        n>>=7
    prefix.append(n)
    return bytes(prefix)+b

sys.path.insert(0,str(Path(__file__).resolve().parents[2]))
from gameplay_patterns import hit_groups

MODES={"standard":0,"taiko":1,"catch":2,"mania":3}

def generate(path, mode=0, pattern="basic"):
    if type(mode) is not int or mode not in MODES.values():
        raise ValueError("Unknown ruleset")
    ruleset=next(k for k,v in MODES.items() if v==mode)
    groups=hit_groups(mode,pattern)
    path.mkdir(parents=True,exist_ok=True)
    for name,seconds,hz,amplitude in (("tone.wav",26,440,.035),("normal-hitnormal.wav",.085,1700,.22),("soft-hitnormal.wav",.085,1700,.22),("taiko-normal-hitnormal.wav",.085,1700,.22),("marker.wav",.085,1700,.22)):
        if seconds<1 and pattern=="dense":seconds=.035
        with wave.open(str(path/name),"wb") as f:
            f.setnchannels(1);f.setsampwidth(2);f.setframerate(44100)
            count=int(seconds*44100)
            f.writeframes(b"".join(struct.pack("<h",int(32767*amplitude*math.sin(2*math.pi*hz*i/44100)*(1 if seconds>1 else min(1,i/64,(count-i)/256)))) for i in range(count)))
    base=(Path(__file__).resolve().parents[1]/"stable-fixture.osu").read_text().split("[HitObjects]")[0].replace("tone.mp3","tone.wav").replace("AppBridge test tone","AppBridge Gameplay Probe").replace("Version: Fixture","Version: Standard probe")
    if mode!=0:
        base=base.replace("Mode: 0",f"Mode: {mode}").replace("Version: Standard probe",f"Version: {ruleset} probe")
    if pattern=="dense":base=base.replace(" probe"," dense probe")
    objects=[(t,x,y) for t,positions in groups for x,y in positions]
    hits="\n".join(f"{x},{y},{t},1,0,1:0:0:100:" for t,x,y in objects)
    beatmap=(base+"[HitObjects]\n"+hits+"\n").encode()
    (path/"probe.osu").write_bytes(beatmap)
    with zipfile.ZipFile(path/"probe.osz","w",zipfile.ZIP_DEFLATED) as z:
        for name in ("probe.osu","tone.wav","normal-hitnormal.wav","soft-hitnormal.wav","taiko-normal-hitnormal.wav","marker.wav"):
            z.write(path/name,name)
    frames=[(0,0 if mode==3 else 256,192,0),(1,0 if mode==3 else 256,192,0)]
    for t,positions in groups:
        x,y=positions[0]
        approach=60 if pattern=="dense" else 200
        if mode==3:
            mask=sum(1<<(x//128) for x,_ in positions)
            frames.extend([(t-approach,0,0,0),(t-10,0,0,0),(t,mask,0,0),(t+30,0,0,0)])
        elif mode==2:
            frames.extend([(t-approach,x,y,0),(t-10,x,y,0),(t,x,y,0),(t+30,x,y,0)])
        else:
            frames.extend([(t-approach,x,y,0),(t-10,x,y,0),(t,x,y,1),(t+30,x,y,0)])
    frames.append((24000,0 if mode==3 else 256,192,0))
    last=0;parts=[]
    for t,x,y,k in frames:
        parts.append(f"{t-last}|{x}|{y}|{k}")
        last=t
    raw=(",".join(parts)+",-12345|0|0|0,").encode()
    compressed=lzma.compress(raw,format=lzma.FORMAT_ALONE)
    compressed=compressed[:5]+struct.pack("<Q",len(raw))+compressed[13:]
    md5=hashlib.md5(beatmap).hexdigest()
    data=(struct.pack("<Bi",mode,20241001)+string(md5)+string("AppBridge Fixture")+string("appbridge-test-replay")
          +struct.pack("<6HiHBi",len(objects),0,0,0,0,0,300*len(objects),len(objects),1,0)+string("0|1,24000|1,")
          +struct.pack("<qi",638660000000000000,len(compressed))+compressed+struct.pack("<q",0))
    (path/"probe.osr").write_bytes(data)
    return md5

if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("path",type=Path);parser.add_argument("--mode",choices=MODES,default="standard")
    parser.add_argument("--pattern",choices=("basic","dense"),default="basic")
    args=parser.parse_args()
    print(f"Offline {args.mode} fixture:",generate(args.path,MODES[args.mode],args.pattern))
