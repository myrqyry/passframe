"""Analyze isolated dense replay audio traces without rewriting any clock."""
import argparse
import json
import re
import statistics
from pathlib import Path

def analyze(game,receiver):
    stages={k:[] for k in ("input","source","mix")}
    packets={"effects":{},"music":{}}
    summaries={};onset_summaries={};hits={};starts=[];ends=[]
    buffering=[]
    configured=[]
    buffer_events=[];buffer_summaries=[]
    def fail(reason):
        return dict(qualified=False,reason=reason,obs_buffering=buffering,
                    observed_counts={k:len(v) for k,v in stages.items()})
    try:
        for line in game.splitlines():
            if line.startswith("PROBE_PLAYER_ENTER "):starts.append(int(line.split()[1]))
            if line.startswith("PROBE_PLAYER_RESULTS "):ends.append(tuple(map(int,line.split()[1:])))
            if line.startswith("PROBE_JUDGEMENT "):
                _,i,obj,when,result,hit,ns=line.split()
                if int(hit)!=1:return fail("Failed judgement")
                hits.setdefault(float(obj),int(ns))
        for line in receiver.splitlines():
            m=re.search(r"adding (\d+) milliseconds of audio buffering, total audio buffering is now (\d+) milliseconds \(source: (.*?)\)",line)
            if m:buffering.append(dict(added_ms=int(m[1]),total_ms=int(m[2]),source=m[3]))
            m=re.search(r"Enabling fixed audio buffering, total audio buffering is now (\d+) milliseconds",line)
            if m:buffering.append(dict(fixed=True,total_ms=int(m[1])))
            if line.startswith("AUDIO_BUFFER_CONFIG "):configured.append(line.removeprefix("AUDIO_BUFFER_CONFIG "))
            if line.startswith("OBS_BUFFER_EVENT "):
                _,ns,kind,total=line.split()
                buffer_events.append(dict(ns=int(ns),kind=kind,total_ms=int(total)))
            if line.startswith("OBS_BUFFER_SUMMARY "):
                buffer_summaries.append(tuple(map(int,line.split()[1:])))
            if line.startswith("AUDIO_PACKET "):
                _,bus,ts,callback,send,receipt,frames,rate=line.split()
                ts,callback,send,receipt,frames,rate=map(int,(ts,callback,send,receipt,frames,rate))
                if bus not in packets or ts in packets[bus] or not (0<callback<=send<=receipt and ts>0 and 1<=frames<=256 and rate in (44100,48000)):
                    return fail("Invalid packet trace")
                packets[bus][ts]=(callback,send,receipt,frames,rate)
            if line.startswith("AUDIO_ONSET "):
                _,stage,ts,pkt,seen=line.split()
                row=tuple(map(int,(ts,pkt,seen)))
                if stage not in stages or min(row)<=0 or row[0]<row[1]:return fail("Invalid onset")
                stages[stage].append(row)
            if line.startswith("AUDIO_TRACE_SUMMARY "):
                _,bus,*nums=line.split()
                if bus in summaries:return fail("Duplicate packet summary")
                summaries[bus]=tuple(map(int,nums))
            if line.startswith("AUDIO_ONSET_SUMMARY "):
                _,stage,*nums=line.split()
                if stage in onset_summaries:return fail("Duplicate onset summary")
                onset_summaries[stage]=tuple(map(int,nums))
        if set(summaries)!=set(packets) or any(summaries[k]!=(len(v),0,0,0) or not v for k,v in packets.items()):
            return fail("Incomplete packet trace")
        if any(onset_summaries.get(k)!=(len(stages[k]),0) for k in ("source","mix")):
            return fail("Incomplete onset trace")
        if len(starts)!=1 or len(ends)!=1 or ends[0][:2]!=(1,0) or len(hits)!=64:return fail("Incomplete gameplay")
        start,end=starts[0],ends[0][2]
        ordered=list(hits.values())
        if not all(start<=x<=end for x in ordered) or any(a>=b for a,b in zip(ordered,ordered[1:])):
            return fail("Invalid judgement order")
        inside={k:[row for row in v if start<=row[0]<=end] for k,v in stages.items()}
        if any(len(v)!=64 or any(a[0]>=b[0] for a,b in zip(v,v[1:])) for v in inside.values()):
            return fail("Wrong stage onset count or order")
        from dense_alignment import align_bursts
        for k,v in inside.items():
            if not align_bursts(ordered,[row[0] for row in v],start,end)["qualified"]:
                return fail("Unqualified stage association: "+k)
        rows=[]
        for j,inp,src,mix in zip(ordered,inside["input"],inside["source"],inside["mix"]):
            ts,pkt,seen=inp
            packet=packets["effects"].get(pkt)
            if packet is None:return fail("Input onset lacks exact packet")
            callback,send,receipt,frames,rate=packet
            if seen!=receipt or not pkt<=ts<pkt+frames*1000000000//rate:return fail("Input onset provenance mismatch")
            if src[2]<receipt-12000000 or mix[2]<receipt-12000000:return fail("Invalid observation ordering")
            rows.append(dict(judgement_ns=j,input_sample_ns=ts,mix_sample_ns=mix[0],mix_observed_ns=mix[2],judgement_to_callback=(callback-j)/1e6,callback_to_send=(send-callback)/1e6,
                 send_to_receipt=(receipt-send)/1e6,receipt_to_source_observed=(src[2]-receipt)/1e6,
                 receipt_to_mix_observed=(mix[2]-receipt)/1e6,judgement_to_input_timestamp=(ts-j)/1e6,
                 judgement_to_source_timestamp=(src[0]-j)/1e6,judgement_to_mix_timestamp=(mix[0]-j)/1e6,
                 judgement_to_mix_observed=(mix[2]-j)/1e6,mix_timestamp_to_observed=(mix[2]-mix[0])/1e6))
        metrics={k:dict(min=min(v),median=statistics.median(v),max=max(v)) for k in rows[0] if not k.endswith("_ns") for v in [[r[k] for r in rows]]}
        report=dict(qualified=True,groups=64,packet_counts={k:len(v) for k,v in packets.items()},
                    obs_buffering=buffering,buffer_configuration=configured,stages_ms=metrics,events=rows,
                    buffer_events=buffer_events,
                    buffer_event_trace_complete=(buffer_summaries==[(len(buffer_events),0)] and len(buffering)==len(buffer_events)
                        and all(a["total_ms"]==b["total_ms"] and a.get("fixed",False)==(b["kind"]=="fixed") for a,b in zip(buffering,buffer_events))),
                    scope="10 ms narrowband onset detection on original test sounds; timestamps are not hardware presentation; source callback is pre-placement timestamp")
        from buffering_guard import assess
        report["buffering_guard"]=assess(report)
        return report
    except (ValueError,KeyError,IndexError,TypeError) as exc:
        return fail("Malformed evidence: "+str(exc))

if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("game",type=Path);p.add_argument("receiver",type=Path)
    a=p.parse_args();r=analyze(a.game.read_text(),a.receiver.read_text())
    print(json.dumps(r,indent=2));raise SystemExit(0 if r["qualified"] else 1)
