#!/usr/bin/env bash
# What programs hear of fingers on the screen, on the desktop that scripts/test_x64_desktop.sh left running. Needs zig.
#   scripts/test_x64_touch.sh DIR
set -uo pipefail
cd "$(dirname "$0")/.."
dir=$1
mkdir -p "$dir/rootfs/t"
zig c++ -target x86_64-windows-gnu -O1 -s -Wall -fno-exceptions -fno-rtti -municode -Wl,--subsystem,windows \
    -o "$dir/rootfs/t/touch.exe" tests/guest/src/touch.cpp -luser32 || exit 1
cat > /tmp/probe.cpp <<'P'
#include <windows.h>
#include <cstdio>
int main() {
    auto *shared = reinterpret_cast<char **>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "gSharedInfo"));
    std::printf("shared %p\n", shared);
    std::fflush(stdout);
    if (!shared) return 1;
    char *psi = shared[0];
    for (int metric : {94, 95}) {
        const int usual = GetSystemMetrics(metric);
        std::printf("metric %d is %x\n", metric, usual);
        for (int at = 0; at < 0x4000; at += 4) {
            auto *p = reinterpret_cast<volatile unsigned *>(psi + at);
            const unsigned was = *p;
            for (unsigned v : {0xC1u, ~was}) {
                *p = v;
                const int now = GetSystemMetrics(metric);
                *p = was;
                if (now != usual) std::printf("  %x: was %x, with %x it is %x\n", at, was, v, now);
            }
        }
        std::fflush(stdout);
    }
    return 0;
}
P
zig c++ -target x86_64-windows-gnu -O1 -s -o "$dir/rootfs/t/probe.exe" /tmp/probe.cpp -luser32
(cd "$dir" && timeout 60 ./pocketnt --root rootfs --log out/probe.log -v --no-console 'C:\t\probe.exe' < /dev/null; tail -5 out/probe.log)
begin=$(wc -l < "$dir/out/desktop.log")
python3 tests/x64/desktop/touch.py test "$dir/rootfs" > "$dir/out/touch.txt"
cat "$dir/out/touch.txt"
tail -n "+$begin" "$dir/out/desktop.log" | grep -aE '\[touch\]|not implemented|crash' | sort | uniq -c | sort -nr | head -40 | cut -c1-250
pkill -x touch.exe
