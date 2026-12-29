#!/usr/bin/env bash
set -euo pipefail
work=$(mktemp -d "$PWD/ratcast-cuda-gl.XXXXXX")
trap 'rm -f "$work"/{small.ts,hd.ts}; rmdir "$work"' EXIT
"$2" -nostdin -v error -f lavfi -i testsrc2=size=320x180:rate=30 -frames:v 30 \
    -c:v libx264 -preset ultrafast -pix_fmt yuv420p -bf 0 -colorspace smpte170m -color_range tv -f mpegts "$work/small.ts"
"$1" "$work/small.ts" smpte170m
"$2" -nostdin -v error -f lavfi -i testsrc2=size=1920x1080:rate=60 -frames:v 30 \
    -threads 2 -c:v libx264 -preset ultrafast -pix_fmt yuv420p -bf 0 -colorspace bt709 -color_range tv -f mpegts "$work/hd.ts"
"$1" "$work/hd.ts" bt709
"$1" "$work/hd.ts" bt709 shared
"$1" "$work/hd.ts" bt709 obs
