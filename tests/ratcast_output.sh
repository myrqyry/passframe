#!/usr/bin/env bash
set -euo pipefail
work=$(mktemp -d "$PWD/ratcast-output.XXXXXX")
sender=
mode=${4:-normal}
suffix=
[[ "$mode" != fault ]] || suffix=-fault
[[ "$mode" != recover ]] || suffix=-recover
cleanup(){
    if [[ -n "$sender" ]]; then wait "$sender" 2>/dev/null || :; fi
    rm -f "$work"/{ready,send.log,receive.log,second.log}
    rmdir "$work"
}
trap cleanup EXIT
port=$(python3 -c 'import socket; s=socket.socket(); s.bind(("127.0.0.1",0)); print(s.getsockname()[1])')
if [[ -n "${APPBRIDGE_RATCAST_HD:-}" ]]; then
    APPBRIDGE_RATCAST_TRACE=1 "$1" "$2" "send$suffix" "$port" "$work/ready" >"$work/send.log" 2>&1 &
else
    APPBRIDGE_RATCAST_TRACE=1 LIBGL_ALWAYS_SOFTWARE=1 "$3" -a "$1" "$2" "send$suffix" "$port" "$work/ready" >"$work/send.log" 2>&1 &
fi
sender=$!
for ((i=0;i<150;i++)); do
    [[ -f "$work/ready" ]] && break
    kill -0 "$sender" 2>/dev/null || { cat "$work/send.log"; exit 1; }
    sleep .05
done
[[ -f "$work/ready" ]] || { cat "$work/send.log"; exit 1; }
receiver_suffix=$suffix
[[ "$mode" != recover ]] || receiver_suffix=-fault
if [[ "$mode" == gpu ]]; then
    APPBRIDGE_RATCAST_TRACE=1 "$1" "$2" "receive" "$port" - >"$work/receive.log" 2>&1 || { cat "$work"/{send,receive}.log; exit 1; }
else
    if ! APPBRIDGE_RATCAST_TRACE=1 LIBGL_ALWAYS_SOFTWARE=1 "$3" -a "$1" "$2" "receive$receiver_suffix" "$port" - >"$work/receive.log" 2>&1; then cat "$work"/{send,receive}.log; exit 1; fi
fi
if [[ "$mode" == recover ]]; then
    sleep 0.5
    if ! APPBRIDGE_RATCAST_TRACE=1 LIBGL_ALWAYS_SOFTWARE=1 "$3" -a "$1" "$2" receive-second "$port" - >"$work/second.log" 2>&1; then cat "$work"/{send,receive,second}.log; exit 1; fi
fi
wait "$sender" || { cat "$work"/{send,receive}.log; exit 1; }
sender=
if [[ "$mode" == fault ]]; then
    grep 'RATCAST_FAULT_TX' "$work/send.log"
elif [[ "$mode" == recover ]]; then
    grep 'RATCAST_TX' "$work/send.log"
    grep 'RATCAST_RX' "$work/receive.log"
    grep 'RATCAST_RX' "$work/second.log"
    grep 'RATCAST_SECOND' "$work/second.log"
    grep 'sender generation 1 started on keyframe' "$work/send.log"
    grep 'retired sender generation' "$work/send.log"
    grep 'sender generation 2 started on keyframe' "$work/send.log"
else
    if [[ -n "${APPBRIDGE_RATCAST_NVENC:-}" ]]; then
        grep 'RATCAST_ENCODER id=obs_nvenc_h264_soft' "$work/send.log"
        grep -Ei 'NVENC|NVIDIA' "$work/send.log" | tail -18
    fi
    if [[ "${APPBRIDGE_RATCAST_NVDEC:-}" == 1 ]]; then
        grep -E 'NVDEC decoded frames=[0-9]+ ' "$work/receive.log"
        python3 - "$work/receive.log" <<'PYTHON'
import re,sys
counts=re.findall(r"NVDEC decoded frames=(\d+) host_transfers=(\d+)",open(sys.argv[1]).read())
assert counts and sum(int(n) for n,_ in counts)>=120, counts
assert all(n==t for n,t in counts), counts
PYTHON
    fi
    if [[ "${APPBRIDGE_RATCAST_PANEL:-}" == 1 ]]; then
        grep 'RATCAST_PANEL started=1 controls_locked=1' "$work/send.log"
        grep 'RATCAST_PANEL stopped=1 restart=1 stale_bytes=0' "$work/send.log"
    fi
    grep 'RATCAST_TX'  "$work/send.log"
    grep 'RATCAST_RX' "$work/receive.log"
    if [[ "$mode" == gpu ]]; then
        grep 'GPU playout' "$work/receive.log"
        if [[ -n "${APPBRIDGE_RATCAST_HD:-}" ]]; then grep 'RATCAST_HD' "$work/receive.log"; fi
        grep 'NVDEC decoded' "$work/receive.log"
        python3 - "$work/send.log" "$work/receive.log" <<'PYTHON'
import os,re,sys
send,receive=[open(p).read() for p in sys.argv[1:]]
counts=re.findall(r"NVDEC decoded frames=(\d+) host_transfers=(\d+)",receive)
assert counts and sum(int(n) for n,_ in counts)>=(1000 if os.getenv("APPBRIDGE_RATCAST_HD") else 120) and all(int(t)==0 for _,t in counts),counts
if os.getenv("APPBRIDGE_RATCAST_HD"):
    slots=re.findall(r"GPU playout submitted=(\d+) published=(\d+)",receive)
    assert len(slots)==1 and slots[0][0]==slots[0][1] and int(slots[0][0])>=1000,slots
    assert sum(int(n) for n,_ in counts)==int(slots[0][0]),(counts,slots)
tx={int(i):int(t) for i,t in re.findall(r"RATCAST_MARK_TX (\d+) (\d+)",send)}
pairs=re.findall(r"RATCAST_MARK_RX (\d+) (\d+) (\d+) (\d+) (\d+)",receive)
matched=0
for i,v,a,vo,ao in pairs:
    i=int(i)
    if 3<=i<=7 and i in tx:
        matched+=1
        print(f"RATCAST_GPU_TIMING id={i} audio_minus_video_ms={(int(a)-int(v))/1e6:.2f} video_observed_ms={(int(vo)-tx[i])/1e6:.2f}")
assert matched>=4, pairs
PYTHON
    else
        python3 "$(dirname "$0")/ratcast_timing.py" "$work/send.log" "$work/receive.log" --require-skew-budget
    fi
fi
