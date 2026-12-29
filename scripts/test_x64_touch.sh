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
(cd "$dir" || exit
 key='HKLM\SOFTWARE\Microsoft\Windows\Tablet PC'
 {
     printf '@echo off\r\n'
     for value in 0x123456C1 0x000A00C1 0x00000AC1 0x0A0000C1 0x00C1000A 0x0AC1; do
         printf 'echo %s\r\nreg add "%s" /v IsTabletPC /t REG_DWORD /d %s /f >nul\r\nC:\\t\\probe.exe\r\n' $value "$key" $value
     done
     printf 'reg delete "%s" /v IsTabletPC /f >nul\r\n' "$key"
 } > rootfs/t/probe.cmd
 timeout 90 ./pocketnt --root rootfs --log out/probe.log -vv --no-console 'C:\Windows\System32\cmd.exe' /c 'C:\t\probe.cmd' < /dev/null)
begin=$(wc -l < "$dir/out/desktop.log")
python3 tests/x64/desktop/touch.py test "$dir/rootfs" > "$dir/out/touch.txt"
cat "$dir/out/touch.txt"
tail -n "+$begin" "$dir/out/desktop.log" | grep -aE '\[touch\]|not implemented|crash' | sort | uniq -c | sort -nr | head -40 | cut -c1-250
pkill -x touch.exe
