#!/usr/bin/env bash
# Runs the self-testing build in Azahar and copies its images and timings.
# Usage: tests/run-emulator.sh <output folder>   ("make AUTOTEST=1" first)
set -u
here=$(cd "$(dirname "$0")/.." && pwd)
sd="${AZAHAR_SD:-$APPDATA/Azahar/sdmc}/raytracer"
azahar="${AZAHAR:-/c/Program Files/Azahar/azahar.exe}"
mkdir -p "$1" "$sd"
rm -f "${sd:?}/log.txt"
"$azahar" -w "$(cygpath -w "$here/raytracer-autotest.3dsx")" >/dev/null 2>&1 &
pid=$!
for _ in $(seq "${TIMEOUT:-60}"); do grep -q '^done' "$sd/log.txt" 2>/dev/null && break; sleep 1; done
kill $pid 2>/dev/null
cp "$sd"/log.txt "$sd"/*.bmp "$1"
grep -q '^done' "$1/log.txt" || { echo "FAILED: the test did not finish"; exit 1; }
cat "$1/log.txt"
