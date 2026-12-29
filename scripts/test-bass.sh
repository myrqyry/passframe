#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
cache="${NUGET_PACKAGES:-$HOME/.nuget/packages}"
managed="$cache/ppy.managedbass/2022.1216.0/lib/netstandard2.1"
mix="$cache/ppy.managedbass.mix/2022.1216.0/lib/netstandard2.1"
native="$cache/ppy.osu.framework.nativelibs/2025.806.0-nativelibs/runtimes/linux-x64/native"
cmake --build build -j2
dotnet build tests/bass/BassTest.csproj -o "$PWD/build/bass-test" -p:BassManagedDir="$managed" -p:BassMixManagedDir="$mix" -p:BaseIntermediateOutputPath="$PWD/build/bass-obj/" -v:q
LD_LIBRARY_PATH="$PWD/build:$native${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" python3 tests/bass/receive.py "$PWD/build/bass-test/BassTest.dll"
LD_LIBRARY_PATH="$PWD/build:$native${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" python3 tests/bass/obs_receive.py "$PWD/build/bass-test/BassTest.dll"
