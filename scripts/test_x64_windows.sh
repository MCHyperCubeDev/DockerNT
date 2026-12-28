#!/usr/bin/env bash
# Runs programs of Windows under the x64 kernel, from the simplest on. What they print and the kernel's logs go to DIR/out.
#   scripts/test_x64_windows.sh DIR     DIR is what scripts/install_x64.sh made
set -uo pipefail
cd "$1"
failed=0
run() {  # name, what the output has to contain, seconds, program and arguments
    local name=$1 want=$2 secs=$3
    shift 3
    timeout -s KILL "$secs" ./pocketnt --root rootfs --log "out/$name.log" -v --no-console "$@" > "out/$name.txt" 2> "out/$name.err" < /dev/null
    local status=$?
    if tr -d '\r' < "out/$name.txt" | grep -qE "$want"; then
        echo "PASS  $name (exit $status)"
        tr -d '\r' < "out/$name.txt" | grep -v '^$' | head -8 | sed 's/^/        /'
    else
        echo "FAIL  $name (exit $status)"
        failed=1
        echo "--- output"; tail -c 1500 "out/$name.txt"; tail -c 1500 "out/$name.err"
        echo "--- log, beginning"; head -40 "out/$name.log" | cut -c1-300
        echo "--- log, end"; tail -60 "out/$name.log" | cut -c1-300
    fi
}
run ver 'Microsoft Windows \[Version 10\.0\.' 30 cmd.exe /c ver
run echo '^hello 42$' 30 cmd.exe /c "set /a n=6*7 >nul & echo hello 42"
run dir 'ntdll\.dll' 30 cmd.exe /c 'dir C:\Windows\System32\ntdll.dll'
run child '^from a child$' 30 cmd.exe /c 'cmd.exe /c echo from a child'
run whoami 'user' 30 whoami.exe
exit $failed
