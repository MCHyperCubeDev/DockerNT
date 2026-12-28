#!/usr/bin/env bash
# What programs hear of fingers on the screen, on the desktop that scripts/test_x64_desktop.sh left running. Needs zig.
#   scripts/test_x64_touch.sh DIR
set -uo pipefail
cd "$(dirname "$0")/.."
dir=$1
mkdir -p "$dir/rootfs/t"
zig c++ -target x86_64-windows-gnu -O1 -s -Wall -fno-exceptions -fno-rtti -municode -Wl,--subsystem,windows \
    -o "$dir/rootfs/t/touch.exe" tests/guest/src/touch.cpp -luser32 || exit 1
zig c++ -target x86_64-windows-gnu -O1 -s -o "$dir/rootfs/t/probe.exe" tests/x64/desktop/probe.cpp -luser32
(cd "$dir" && POCKETNT_X=1 timeout 60 ./pocketnt --root rootfs --log out/probe.log -vv --no-console 'C:\t\probe.exe' < /dev/null
 grep -aE 'NtUserGetAsyncKeyState\(7' -A6 out/probe.log | grep -avE -- '->|^--' | awk '/AsyncKeyState/ {last=$0; next} {if (last) print last; last=""; print}' | cut -c1-200 | head -150)
begin=$(wc -l < "$dir/out/desktop.log")
python3 tests/x64/desktop/touch.py test "$dir/rootfs" > "$dir/out/touch.txt"
cat "$dir/out/touch.txt"
tail -n "+$begin" "$dir/out/desktop.log" | grep -aE '\[touch\]|not implemented|crash' | sort | uniq -c | sort -nr | head -40 | cut -c1-250
pkill -x touch.exe
