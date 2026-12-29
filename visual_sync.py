"""Join actual diagnostic marker pixels to draw observations and audio-stage evidence."""
import argparse
import json
import statistics
from pathlib import Path

def qualify(game,receiver,audio):
    def fail(reason,**kw):
        return dict(qualified=False,reason=reason,automatic_correction_allowed=False,**kw)
    try:
        hits=[];draws=[];captures=[];summaries=[]
        for line in game.splitlines():
            if line.startswith("PROBE_JUDGEMENT "):
                _,id,_,_,_,hit,ns=line.split()
                if hit!="1":return fail("Failed judgement")
                hits.append((int(id),int(ns)))
            if line.startswith("PROBE_VISUAL_DRAW "):
                draws.append(tuple(map(int,line.split()[1:])))
        for line in receiver.splitlines():
            if line.startswith("PROBE_VISUAL_CAPTURE "):captures.append(tuple(map(int,line.split()[1:])))
            if line.startswith("PROBE_VISUAL_SUMMARY "):summaries.append(int(line.split()[1]))
        expected=list(range(1,65))
        counts=dict(judgements=len(hits),draws=len(draws),captures=len(captures))
        if summaries!=[len(captures)] or any([r[0] for r in seq]!=expected for seq in (hits,draws,captures)):
            return fail("Missing, repeated or unordered visual identity",**counts)
        ages=[]
        for (_,j),(_,d),(_,v,seen) in zip(hits,draws,captures):
            if not 0<j<=d<=seen or not 0<v<=seen+100000000 or seen-d>500000000 or d-j>250000000:
                return fail("Invalid visual observation provenance",**counts)
            ages.append((seen-d)/1e6)
        visual=dict(visual_qualified=True,draw_to_capture_observed_ms=dict(min=min(ages),median=statistics.median(ages),max=max(ages)))
        if audio.get("qualified") is not True or audio.get("groups")!=64 or len(audio["events"])!=64:
            return fail("Audio stages unqualified",**counts,**visual)
        rows=[]
        for (i,j),(_,d),(_,v,seen),a in zip(hits,draws,captures,audio["events"]):
            if a["judgement_ns"]!=j or not 0<j<=d<=seen or not 0<v<=seen+100000000:
                return fail("Invalid event provenance",**counts)
            if seen-d>500000000 or d-j>250000000:
                return fail("Visual observation exceeds association envelope",**counts)
            src=(a["input_sample_ns"]-d)/1e6
            out=(a["mix_sample_ns"]-v)/1e6
            rows.append(dict(id=i,source_delta_ms=src,output_delta_ms=out,transport_differential_ms=out-src,
                             judgement_to_draw_ms=(d-j)/1e6,draw_to_capture_observed_ms=(seen-d)/1e6,
                             mixed_audio_minus_video_observed_ms=(a["mix_observed_ns"]-seen)/1e6))
        def dist(k):
            v=[r[k] for r in rows]
            return dict(min=min(v),median=statistics.median(v),max=max(v))
        return dict(qualified=True,visual_qualified=True,matched=64,**counts,automatic_correction_allowed=False,
                    buffering_status=audio.get("buffering_guard",{}).get("status","unknown"),
                    **{k:dist(k) for k in rows[0] if k!="id"},events=rows,
                    scope="Rendered diagnostic marker draw submission and captured pixels, estimated PCM sample time and raw OBS sample timestamps; not physical presentation, immutable full-frame revision or encoded output.")
    except (KeyError,ValueError,TypeError,IndexError) as e:return fail("Malformed evidence: "+str(e))

if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("game",type=Path);p.add_argument("receiver",type=Path)
    a=p.parse_args()
    from audio_stages import analyze
    g=a.game.read_text();r=a.receiver.read_text()
    result=qualify(g,r,analyze(g,r))
    print(json.dumps(result,indent=2));raise SystemExit(0 if result["qualified"] else 1)
