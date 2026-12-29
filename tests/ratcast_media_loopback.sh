#!/usr/bin/env bash
set -euo pipefail
probe=$1
ffmpeg=$2
work=$(mktemp -d "$PWD/ratcast-media.XXXXXX")
trap 'rm -f "$work"/{input.ts,output.ts,input.md5,output.md5}; rmdir "$work"' EXIT
"$ffmpeg" -nostdin -v error -f lavfi -i testsrc2=size=320x180:rate=30 -f lavfi -i sine=frequency=440:sample_rate=48000 -t 2 -threads 1 -c:v libx264 -preset ultrafast -pix_fmt yuv420p -c:a aac -f mpegts "$work/input.ts"
"$probe" "$work/input.ts" "$work/output.ts"
cmp "$work/input.ts" "$work/output.ts"
for name in input output; do
    "$ffmpeg" -nostdin -v error -i "$work/$name.ts" -map 0:v:0 -map 0:a:0 -f framemd5 "$work/$name.md5"
done
cmp "$work/input.md5" "$work/output.md5"
awk -F, '/^0,/{v++} /^1,/{a++} END {printf "Decoded video frames: %d; audio blocks: %d\n", v, a; exit !(v>=60 && a>=90)}' "$work/output.md5"
