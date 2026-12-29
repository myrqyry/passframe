#!/usr/bin/env python3
"""Local optional telemetry, not a playback clock or an audio correction engine."""
import argparse
import bisect
from collections import deque, OrderedDict
import json
import math
import os
from pathlib import Path
import socket
import stat
import struct
import time

FRAME = struct.Struct("<IIQQQQ")

def distribution(values):
    if not values:
        return None
    ordered = sorted(values)
    return {f"p{p}": round(ordered[math.ceil(len(ordered)*p/100)-1]/1e6, 6)
            for p in (50, 95, 99)}

class FrameTrace:
    def __init__(self, limit=100000):
        if limit < 1:
            raise ValueError("sample limit must be positive")
        self.limit = limit
        self.draw = deque(maxlen=limit)
        self.swap = deque(maxlen=limit)
        self.intervals = deque(maxlen=limit)
        self.last_seq = self.last_done = self.frames = self.missing = self.invalid = 0
        self.delivery = deque(maxlen=limit)
        self.stale = self.resumed = self.producer_stalls = 0
        self.latest_sequence = self.latest_done = 0
        self.stale_pending = False

    def add(self, data, received_ns=None):
        if len(data) != FRAME.size:
            self.invalid += 1
            return False
        magic, version, seq, draw, swap, done = FRAME.unpack(data)
        if (magic != 0x31544641 or version != 1 or not seq or
                not 0 < draw <= swap <= done or
                seq <= self.last_seq or draw < self.last_done or
                (received_ns is not None and (type(received_ns) is not int or received_ns < done))):
            self.invalid += 1
            return False
        if self.last_seq:
            self.missing += seq-self.last_seq-1
            if seq == self.last_seq+1:
                self.intervals.append(done-self.last_done)
                if done-self.last_done>50000000:self.producer_stalls+=1
        self.draw.append(swap-draw)
        self.swap.append(done-swap)
        self.last_seq, self.last_done = seq, done
        self.frames += 1
        if received_ns is not None:
            age=received_ns-done
            self.delivery.append(age)
            if age>50000000:
                self.stale+=1
                self.stale_pending=True
            else:
                self.latest_sequence,self.latest_done=seq,done
                if self.stale_pending:self.resumed+=1
                self.stale_pending=False
        return True

    def report(self, now_ns=None):
        freshness={"observed":bool(self.delivery),"stale":self.stale,"resumed":self.resumed,
                   "producer_stalls":self.producer_stalls,
                   "delivery_ms":distribution(self.delivery),"latest_sequence":self.latest_sequence or None}
        if now_ns is not None:
            freshness["latest_age_ms"]=(now_ns-self.latest_done)/1e6 if self.latest_done else None
            freshness["current"]=bool(self.latest_done and 0<=now_ns-self.latest_done<=50000000)
        return {"frames":self.frames, "missing_sequences":self.missing,
                "invalid":self.invalid, "sample_limit":self.limit,
                "draw_ms":distribution(self.draw), "swap_ms":distribution(self.swap),
                "adjacent_intervals_ms":distribution(self.intervals), "freshness":freshness}

class BeatmapTimeline:
    """Limited legacy .osu timing/effect/break reader; not a full ruleset parser."""
    def __init__(self, points, effects, breaks):
        self.points, self.effects, self.breaks = points, effects, breaks
        self.point_times = [p[0] for p in points]
        self.effect_times = [p[0] for p in effects]

    @classmethod
    def parse(cls, data):
        points, effects, breaks = [], [], []
        section = ""
        for line in data.lstrip("\ufeff").splitlines():
            line = line.strip()
            if not line or line.startswith("//"):
                continue
            if line.startswith("[") and line.endswith("]"):
                section = line
                continue
            fields = line.split(",")
            if section == "[TimingPoints]":
                if len(fields) < 8:
                    raise ValueError("Expected complete v14 timing point")
                offset, length = map(float,fields[:2])
                meter, inherited, flags = int(fields[2]), int(fields[6]), int(fields[7])
                if not math.isfinite(offset) or not math.isfinite(length) or meter < 1 or inherited not in (0,1) or flags < 0:
                    raise ValueError("Invalid timing point")
                if inherited:
                    if length <= 0: raise ValueError("Invalid beat length")
                    points.append((offset,length,meter))
                effects.append((offset,bool(flags & 1)))
            elif section == "[Events]" and fields[0] in ("2","Break"):
                start,end = map(float,fields[1:3])
                if not math.isfinite(start) or not math.isfinite(end) or start>=end:
                    raise ValueError("Invalid break")
                breaks.append((start,end))
        return cls(sorted(points,key=lambda p:p[0]), sorted(effects,key=lambda p:p[0]), sorted(breaks))

    def at(self, ms):
        if not math.isfinite(ms):
            raise ValueError("Invalid map time")
        i = bisect.bisect_right(self.point_times,ms)-1
        e = bisect.bisect_right(self.effect_times,ms)-1
        result={"map_time_ms":ms,"bpm":None,"meter":None,"beat_phase":None,
                "measure_phase":None,"kiai":self.effects[e][1] if e>=0 else False,
                "break":any(a<=ms<b for a,b in self.breaks)}
        if i>=0:
            start,length,meter=self.points[i]
            beats=(ms-start)/length
            result.update(bpm=60000/length,meter=meter,beat_phase=beats%1,measure_phase=(beats%meter)/meter)
        return result

class CompanionState:
    """StreamCompanion sends sparse deltas, not atomic clock samples."""
    fields_map = {"time":"map_time_ms", "mapid":"map_id", "status":"status",
                  "combo":"combo", "ppIfMapEndsNow":"pp", "currentBpm":"bpm",
                  "isBreakTime":"break"}
    def __init__(self):
        self.fields, self.observed = {}, {}

    def ingest(self, message, now):
        if len(message)>65536:
            raise ValueError("Oversized companion message")
        raw=json.loads(message)
        if not isinstance(raw,dict):
            raise ValueError("Expected token object")
        delta={}
        for key, target in self.fields_map.items():
            if key not in raw: continue
            value=raw[key]
            if key=="status":
                if not isinstance(value,(str,int)) or isinstance(value,bool) or (isinstance(value,str) and len(value)>64):
                    raise ValueError("Invalid status")
            elif not isinstance(value,(int,float)) or isinstance(value,bool) or not math.isfinite(value):
                raise ValueError("Invalid token: "+key)
            elif key in ("mapid","combo","isBreakTime") and (not isinstance(value,int) or (key in ("mapid","combo") and value<0) or (key=="isBreakTime" and value not in (0,1))):
                raise ValueError("Invalid integer token: "+key)
            if key=="time":
                value*=1000
                if not math.isfinite(value): raise ValueError("Invalid map time")
            if key=="isBreakTime": value=bool(value)
            delta[target]=value
        # A map transition invalidates old map-specific values. Same-map retries
        # are still approximate and must not drive a media sync correction.
        if "map_id" in delta and delta["map_id"]!=self.fields.get("map_id"):
            self.fields.clear()
            self.observed.clear()
        self.fields.update(delta)
        self.observed.update({key:now for key in delta})
        return {"source":"streamcompanion", "clock":"receiver_observation",
                "fields":dict(self.fields), "observed_ns":dict(self.observed)}

def companion(seconds, port=20727):
    # Optional dependency, no automatic installation and no external networking.
    from websockets.sync.client import connect
    from websockets.exceptions import ConnectionClosed
    state=CompanionState()
    with connect(f"ws://127.0.0.1:{port}/tokens?ups=20",open_timeout=3,
                 close_timeout=1,max_size=65536,max_queue=8,proxy=None) as ws:
        ws.send(json.dumps(list(CompanionState.fields_map)))
        end=time.monotonic()+seconds
        count=0
        while time.monotonic()<end:
            try:
                message=ws.recv(timeout=max(.001,min(.25,end-time.monotonic())))
            except TimeoutError:
                continue
            except ConnectionClosed:
                break
            report=state.ingest(message,time.monotonic_ns())
            print(json.dumps(report),flush=True)
            count+=1
        return count

class RhythmState:
    """Atomic native ruleset snapshots; map time may legitimately rewind."""
    def __init__(self):
        self.sessions = OrderedDict()

    def ingest(self, message, now):
        if len(message)>4096: raise ValueError("Oversized rhythm snapshot")
        f=json.loads(message)
        if not isinstance(f,dict) or type(f.get("version")) is not int or f["version"]!=1:
            raise ValueError("Invalid rhythm version")
        session=f.get("session")
        mode=f.get("mode")
        if not isinstance(session,str) or len(session)!=32 or any(c not in "0123456789abcdef" for c in session):
            raise ValueError("Invalid session")
        if mode not in ("groovecoaster","musicdiver"): raise ValueError("Invalid mode")
        ints=("sequence","source_ns","score","combo","input_mask","judged_count","miss_count")
        for key in ints:
            if type(f.get(key)) is not int or not 0<=f[key]<=2**63-1: raise ValueError("Invalid "+key)
        if not f["sequence"] or not f["source_ns"] or f["input_mask"]>(3 if mode=="groovecoaster" else 255) or f["miss_count"]>f["judged_count"]:
            raise ValueError("Invalid snapshot count")
        signals=("accuracy","health","beat","phase","energy","bass","mids","highs","onset")
        for key in ("map_time_ms",)+signals:
            v=f.get(key)
            if type(v) not in (int,float) or not math.isfinite(v) or (key!="map_time_ms" and not 0<=v<=1):
                raise ValueError("Invalid "+key)
        flags=("replay","paused","fever","kiai","has_audio")
        if any(type(f.get(key)) is not bool for key in flags): raise ValueError("Invalid flag")
        previous=self.sessions.get(session)
        if previous is not None:
            old_mode, old_sequence, old_ns=previous
            if mode!=old_mode or f["sequence"]<=old_sequence or f["source_ns"]<old_ns:
                raise ValueError("Stale or inconsistent rhythm snapshot")
        self.sessions[session]=(mode,f["sequence"],f["source_ns"])
        self.sessions.move_to_end(session)
        if len(self.sessions)>32: self.sessions.popitem(last=False)
        fields={k:f[k] for k in ("version","session","mode","map_time_ms")+ints+signals+flags}
        return {"source":"native_ruleset","clock":"producer_monotonic",
                "received_ns":now,"fields":fields}

def rhythm(seconds):
    root=Path(os.environ["XDG_RUNTIME_DIR"])
    st=root.lstat()
    if not root.is_absolute() or not stat.S_ISDIR(st.st_mode) or st.st_uid!=os.geteuid() or st.st_mode&0o077:
        raise ValueError("Require a private runtime directory")
    path=root/"appbridge-rhythm-v1.sock"
    state=RhythmState()
    count=0
    with socket.socket(socket.AF_UNIX,socket.SOCK_DGRAM) as s:
        s.bind(str(path))
        identity=path.lstat()
        try:
            path.chmod(0o600)
            s.settimeout(.2)
            end=time.monotonic()+seconds
            while time.monotonic()<end:
                try: data=s.recv(4097)
                except socket.timeout: continue
                try: row=state.ingest(data,time.monotonic_ns())
                except (ValueError,UnicodeError,OverflowError): continue
                print(json.dumps(row,allow_nan=False),flush=True)
                count+=1
        finally:
            try:
                current=path.lstat()
                if (current.st_dev,current.st_ino)==(identity.st_dev,identity.st_ino): path.unlink()
            except FileNotFoundError: pass
    return count

def receive(seconds, raw=None):
    root=Path(os.environ["XDG_RUNTIME_DIR"])
    st=root.lstat()
    if not root.is_absolute() or not stat.S_ISDIR(st.st_mode) or st.st_uid!=os.geteuid() or st.st_mode&0o077:
        raise ValueError("Require a private runtime directory")
    path=root/"appbridge-frame-v1.sock"
    trace=FrameTrace()
    with socket.socket(socket.AF_UNIX,socket.SOCK_DGRAM) as s:
        s.bind(str(path)) # refuse existing endpoint, even if stale
        identity=path.lstat()
        try:
            path.chmod(0o600)
            s.settimeout(.2)
            end=time.monotonic()+seconds
            while time.monotonic()<end:
                try:
                    data=s.recv(FRAME.size+1)
                except socket.timeout:
                    continue
                if trace.add(data,received_ns=time.monotonic_ns()) and raw is not None and trace.frames<=trace.limit:
                    raw.write(data)
        finally:
            try:
                current=path.lstat()
                if (current.st_dev,current.st_ino)==(identity.st_dev,identity.st_ino):
                    path.unlink()
            except FileNotFoundError:
                pass
    return trace.report(now_ns=time.monotonic_ns())

def main():
    p=argparse.ArgumentParser(description=__doc__)
    sub=p.add_subparsers(dest="action",required=True)
    r=sub.add_parser("frames");r.add_argument("--seconds",type=int,default=20);r.add_argument("--raw",type=Path)
    c=sub.add_parser("companion");c.add_argument("--seconds",type=int,default=20);c.add_argument("--port",type=int,default=20727)
    n=sub.add_parser("rhythm");n.add_argument("--seconds",type=int,default=20)
    b=sub.add_parser("beatmap");b.add_argument("path",type=Path);b.add_argument("--time-ms",type=float,required=True)
    args=p.parse_args()
    if args.action=="frames":
        if not 1<=args.seconds<=120: p.error("seconds must be 1–120")
        if args.raw:
            with args.raw.open("xb") as raw:
                report=receive(args.seconds,raw)
        else:
            report=receive(args.seconds)
        print(json.dumps(report,indent=2))
        return 0 if report["frames"] and not report["invalid"] else 1
    if args.action=="rhythm":
        if not 1<=args.seconds<=120: p.error("seconds must be 1–120")
        return 0 if rhythm(args.seconds) else 1
    if args.action=="companion":
        if not 1<=args.seconds<=120 or not 1<=args.port<=65535: p.error("invalid duration or port")
        try:
            return 0 if companion(args.seconds,args.port) else 1
        except (ImportError,OSError,ValueError) as error:
            p.exit(2,f"Companion unavailable: {error}\n")
    print(json.dumps(BeatmapTimeline.parse(args.path.read_text(encoding="utf-8-sig")).at(args.time_ms),indent=2))
    return 0

if __name__=="__main__":
    raise SystemExit(main())
