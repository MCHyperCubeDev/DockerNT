#!/usr/bin/env bash
# Runs 32-bit programs under the x64 kernel: Windows' own, ours, and other people's. What they print and the kernel's logs go to DIR/out.
#   scripts/test_x64_x86.sh DIR [console|guest|desktop ...]     DIR is what scripts/install_x64.sh made
# "desktop" needs a session named test that is running (scripts/test_x64_desktop.sh), and Pillow.
set -uo pipefail
cd "$(dirname "$0")/.."
dir=$(realpath "$1") failed=0
shift
[[ $# -gt 0 ]] || set -- console guest desktop

# Where Linux itself ended a process, for which the kernel has no word: registers and our own functions, nothing of what is in memory.
# Needs gdb and "core.%p" in /tmp as Linux' pattern for cores.
ulimit -c unlimited 2>/dev/null
state_at_death() {
    local core
    command -v gdb >/dev/null || return 0
    for core in /tmp/core.*; do
        [[ -f $core ]] || continue
        echo "--- $core"
        gdb -q -batch -ex 'p $_siginfo.si_signo' -ex 'p $_siginfo.si_code' -ex 'p $_siginfo._sifields._sigfault.si_addr' -ex 'info registers' \
            -ex 'bt 16' -ex 'info threads' "$dir/pocketnt" "$core" 2>&1 | grep -v '^warning\|^\[New LWP' | head -80
    done
    rm -f /tmp/core.*
}

run() {  # name, what the output has to contain, seconds, program and arguments
    local name=x86-$1 want=$2 secs=$3 status
    shift 3
    (cd "$dir" && timeout -s KILL "$secs" ./pocketnt --root rootfs --log "out/$name.log" -v --no-console "$@" > "out/$name.txt" 2> "out/$name.err" < /dev/null)
    status=$?
    if tr -d '\r\0' < "$dir/out/$name.txt" | grep -qE "$want"; then
        echo "PASS  $name (exit $status)"
        tr -d '\r\0' < "$dir/out/$name.txt" | grep -v '^$' | head -6 | sed 's/^/        /'
    else
        echo "FAIL  $name (exit $status)"
        failed=1
        echo "--- output"; tail -c 1500 "$dir/out/$name.txt" | tr -d '\0'; tail -c 1500 "$dir/out/$name.err"
        echo "--- log, beginning"; head -40 "$dir/out/$name.log" | cut -c1-300
        echo "--- log, end"; tail -90 "$dir/out/$name.log" | cut -c1-300
        [[ $status != 139 ]] || state_at_death
    fi
}

fetch() {  # URL, sha256, file
    [[ -f $3 ]] || curl -fsSL --retry 3 -o "$3" "$1" || return 1
    [[ -z $2 ]] || sha256sum --quiet -c <<< "$2  $3"
}

w='C:\Windows\SysWOW64'
console() {
    run ver 'Microsoft Windows \[Version 10\.0\.' 30 "$w\\cmd.exe" /c ver
    run environment '^x86 AMD64 C:\\Program Files \(x86\)' 30 "$w\\cmd.exe" /c 'echo %PROCESSOR_ARCHITECTURE% %PROCESSOR_ARCHITEW6432% %ProgramFiles%'
    run redirected 'no differences' 30 "$w\\cmd.exe" /c 'fc /b C:\Windows\System32\ntdll.dll C:\Windows\SysWOW64\ntdll.dll'
    run child '^from a child$' 30 "$w\\cmd.exe" /c 'cmd.exe /c echo from a child'
    run from64 '^x86$' 30 cmd.exe /c "$w\\cmd.exe /c echo %PROCESSOR_ARCHITECTURE:AMD64=x86%"
    run to64 '^PROCESSOR_ARCHITECTURE=AMD64$' 30 "$w\\cmd.exe" /c 'C:\Windows\Sysnative\cmd.exe /c set PROCESSOR_ARCHITECTURE'
    run whoami 'user' 30 "$w\\whoami.exe"
    run registry 'ProgramFilesDir.*\(x86\)' 30 "$w\\reg.exe" query 'HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion' /v ProgramFilesDir
    run powershell '^4 True 5050$' 120 "$w\\WindowsPowerShell\\v1.0\\powershell.exe" -NoProfile -Command '"$([IntPtr]::Size) $([Environment]::Is64BitOperatingSystem) $((1..100 | Measure-Object -Sum).Sum)"'
    # Other people's. Both are published as 32-bit programs.
    local work=$dir/rootfs/x86
    mkdir -p "$work"
    if fetch https://github.com/ip7z/7zip/releases/download/26.00/7zr.exe 4bec0bc59836a890a11568b58bd12a3e7b23a683557340562da211b6088058ba "$work/7zr.exe"; then
        run 7zip 'Everything is Ok' 90 "$w\\cmd.exe" /c 'cd /d C:\x86 && 7zr.exe a -mx1 -bd t.7z C:\Windows\SysWOW64\shell32.dll && 7zr.exe t -bd t.7z'
        run 7zip-threads '^Tot:' 90 'C:\x86\7zr.exe' b 1 -mmt4 -md20
    else
        echo 'SKIP  7-Zip cannot be downloaded'
    fi
}

guest() {  # the kernel's own tests (tests/guest), as 32-bit programs
    local tests=(threads fibers files process basic reg pipes messages sharing changes firsthand pressed layered labels closing resources
                 clients user32 known scrolldc hotkeys links connections clock)
    # BASELINE=1: as 64-bit ones first, to tell what fails there too.
    [[ -z ${BASELINE:-} ]] || X64=1 NO_BUILD=1 NO_DRIVERS=1 PNT_DIR=$dir ./scripts/test_local.sh "${tests[@]}" | sed 's/^/[64] /'
    X86=1 NO_BUILD=1 NO_DRIVERS=1 PNT_DIR=$dir ./scripts/test_local.sh "${tests[@]}" || failed=1
}

desktop() {
    # shellcheck disable=SC2034  # for lib_x64_pictures.sh
    . scripts/lib_x64_pictures.sh
    picture x86-notepad --run "$w\\notepad.exe" --wait 60 --settle 4 --input 't A 32-bit program on Linux, without a virtual machine.'
    picture x86-regedit --run "$w\\regedt32.exe" --wait 60 --settle 5
    local work=$dir/rootfs/x86
    mkdir -p "$work/npp"
    if fetch https://github.com/notepad-plus-plus/notepad-plus-plus/releases/download/v8.9.1/npp.8.9.1.portable.zip 3e1b4bf90d1a12fe7743784fdf79136a41ed3cf5d74283512e6de71eff21b8bd "$work/npp.zip"; then
        unzip -qo "$work/npp.zip" -d "$work/npp"
        file "$work/npp/notepad++.exe"
        picture x86-notepad++ --run 'C:\x86\npp\notepad++.exe' --title 'Notepad' --wait 60 --settle 6
    else
        echo 'SKIP  Notepad++ cannot be downloaded'
    fi
}
for part; do "$part"; done
exit $failed
