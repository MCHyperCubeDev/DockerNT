#!/usr/bin/env bash
# What programs hear of fingers: tests/guest/src/touch.cpp in the running session named test, compared with
# tests/x64/desktop/touch.expected. How far a thrown finger rolls depends on when the kernel hears of it, so that is not compared.
#   scripts/test_x64_touch.sh DIR
set -uo pipefail
cd "$(dirname "$0")/.."
dir=$1
mkdir -p "$dir/rootfs/t"
zig c++ -target x86_64-windows-gnu -O1 -s -Wall -fno-exceptions -fno-rtti -municode -Wl,--subsystem,windows \
    -o "$dir/rootfs/t/touch.exe" tests/guest/src/touch.cpp -luser32 || exit 1
python3 tests/x64/desktop/touch.py test "$dir/rootfs" > "$dir/out/touch.txt"
failed=$?
pkill -x touch.exe
if ! diff <(tr -d '\r' < tests/x64/desktop/touch.expected) <(tr -d '\r' < "$dir/out/touch.txt" | sed -E 's/wheel -[0-9]{4,},/wheel -MANY,/') || ((failed)); then
    echo 'FAIL  what programs hear of fingers'
    exit 1
fi
echo 'PASS  what programs hear of fingers'
