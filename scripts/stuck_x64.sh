#!/usr/bin/env bash
# Where the threads of programs that hang under build/linux-x64/pocketnt are. Needs gdb, and the right to look at them (root).
#   scripts/stuck_x64.sh NAME     every process of that name, as chrome.exe
set -uo pipefail
cd "$(dirname "$0")"
for pid in $(pgrep -x -- "$1"); do
    [[ $(readlink "/proc/$pid/exe") == */pocketnt ]] || continue
    echo "== $1, process $pid"
    timeout 60 gdb -q -nx -batch -p "$pid" -x stuck_x64.py 2>&1 | grep -vE '^(\[New LWP|\[Thread debug|Using host|warning:|\[Inferior|0x[0-9a-f]+ in |$)'
done
