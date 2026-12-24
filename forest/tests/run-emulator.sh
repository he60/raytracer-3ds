#!/usr/bin/env bash
# Runs all parts of the self-test in Azahar, at the same time, and copies images and timings.
# Usage: tests/run-emulator.sh <output folder>   ("make AUTOTEST=1", 2 and 3 first)
set -u
here=$(cd "$(dirname "$0")/.." && pwd)
sd="${AZAHAR_SD:-$APPDATA/Azahar/sdmc}/ray-forest"
azahar="${AZAHAR:-/c/Program Files/Azahar/azahar.exe}"
mkdir -p "$1" "$sd"
rm -f "${sd:?}/log.txt" "${sd:?}/walk.txt" "${sd:?}/sound.txt"
run() { # half, log
    "$azahar" -w "$(cygpath -w "$here/ray-forest-autotest$1.3dsx")" >/dev/null 2>&1 &
    local pid=$!
    for _ in $(seq "${TIMEOUT:-90}"); do grep -q '^done' "$sd/$2" 2>/dev/null && break; sleep 1; done
    kill $pid 2>/dev/null
    grep -q '^done' "$sd/$2"
}
run 1 log.txt & first=$!
run 2 walk.txt & second=$!
run 3 sound.txt & third=$!
wait $first; a=$?
wait $second; b=$?
wait $third; c=$?
cp "$sd"/log.txt "$sd"/walk.txt "$sd"/sound.txt "$sd"/*.bmp "$sd"/sound-*.wav "$1"
cat "$1/log.txt" "$1/walk.txt" "$1/sound.txt"
[ $a = 0 ] && [ $b = 0 ] && [ $c = 0 ] || { echo "FAILED: the test did not finish"; exit 1; }
! grep -q FAIL "$1/log.txt" "$1/walk.txt" "$1/sound.txt"
