#!/usr/bin/env bash
# Recreate the offline test only from pinned, already downloaded inputs.
set -euo pipefail
cd "$(dirname "$0")/.."
archives=$(realpath "${1:?Pass the directory containing the pinned Winello archives}")
payload=$(realpath "${2:-.deps/stable-current}")
(
 cd "$archives"
 sha256sum -c <<'HASHES'
009cfe18c144e16348b1aa7e3b561c793235a8591fb0b2affa5a2acea7682743  osu-winello-prefix.tar.xz
87e9e7319d51d40fea2b80cf8ba7b16d7c9f0707b0c878ede9902abd2aa8894c  wine-osu-winello-fonts-wow64-11.12-3-x86_64.tar.xz
HASHES
)
python3 - "$payload" <<'PY'
import hashlib,json,sys,pathlib
root=pathlib.Path(sys.argv[1])
manifest=json.load(open('docs/stable40-20261130-manifest.json'))
for item in manifest:
    p=root/item['filename']
    if not p.is_file() or p.stat().st_size!=item['size'] or hashlib.file_digest(p.open('rb'),'sha256').hexdigest()!=item['sha256']:
        raise SystemExit(f'Invalid stable payload: {p}')
print(f'{len(manifest)} stable files verified')
PY
# The archives unpack to ~2.5 GB. Keep the existing disk guardrail intact.
available=$(df -B1 --output=avail /dev/shm | tail -1)
(( available >= 4*1024*1024*1024 )) || { echo "Insufficient temporary space" >&2; exit 2; }
w=$(mktemp -d /dev/shm/appbridge-winello.XXXXXX)
echo "Isolated fixture directory: $w"
tar --no-same-owner --no-same-permissions -xJf "$archives/osu-winello-prefix.tar.xz" -C "$w"
tar --no-same-owner --no-same-permissions -xJf "$archives/wine-osu-winello-fonts-wow64-11.12-3-x86_64.tar.xz" -C "$w"
mkdir -p "$w"/{home,config,data,cache,runtime,client}
chmod 700 "$w/runtime"
g="$w/osu-prefix/drive_c/AppBridgeOsu"
mkdir "$g"
python3 - "$payload" "$g" <<'PY'
import json,pathlib,shutil,sys
for item in json.load(open('docs/stable40-20261130-manifest.json')):
    shutil.copyfile(pathlib.Path(sys.argv[1])/item['filename'],pathlib.Path(sys.argv[2])/item['filename'])
PY
printf '_ReleaseStream = Stable40\r\n_UpdateFailCount = 0\r\n' > "$g/osu!.cfg"
printf 'BeatmapDirectory = Songs\r\nCompatibilityContext = 1\r\nFullscreen = 0\r\nWidth = 960\r\nHeight = 540\r\nMenuMusic = 0\r\nVolumeUniversal = 100\r\nVolumeMusic = 80\r\nVolumeEffect = 80\r\n' > "$g/osu!.$(id -un).cfg"
m="$g/Songs/AppBridge Synthetic"
mkdir -p "$m"
ffmpeg -hide_banner -loglevel error -y -f lavfi -i 'sine=frequency=440:sample_rate=44100:duration=90' -af 'volume=0.25' -c:a libmp3lame -b:a 128k "$m/tone.mp3"
cp tests/stable-fixture.osu "$m/fixture.osu"
touch "$w/.appbridge-stable-fixture"
printf '%s\n' "$w"
