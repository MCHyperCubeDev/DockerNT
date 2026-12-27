#!/usr/bin/env bash
# Builds the kernel for x86-64 Linux and runs a program of our own under it, with a stand-in for ntdll.dll. Needs no file
# of Windows. Needs cmake, ninja, g++ and gcc-mingw-w64-x86-64.
set -euo pipefail
cd "$(dirname "$0")/.."
out=build/x64/kernel root=build/x64/kernel/rootfs
./scripts/build_kernel_x64.sh
mkdir -p "$out"
"${CXX:-g++}" -std=c++20 -O2 -Wall -Wextra -Werror tests/x64/sound_mix.cpp -o "$out/sound_mix"
"$out/sound_mix" build/linux-x64/pntsound
mkdir -p "$root/Windows/System32" "$root/Users/user"
cc="x86_64-w64-mingw32-gcc -O1 -Wall -Wno-unused-value -Wno-unused-function -ffreestanding -fno-builtin -fno-asynchronous-unwind-tables -mno-stack-arg-probe -nostdlib"
$cc -shared -Wl,-e,0 -Wl,--image-base,0x180000000 -o "$root/Windows/System32/ntdll.dll" tests/x64/kernel/ntdll.c
$cc -Wl,-e,entry -Wl,--subsystem,console -Wl,--image-base,0x140000000 -o "$root/program.exe" tests/x64/kernel/program.c
$cc -Wl,-e,entry -Wl,--subsystem,console -Wl,--image-base,0x140000000 -o "$root/wait.exe" tests/x64/kernel/wait.c
python3 tests/x64/kernel/make_root.py "$root/Windows/System32"
status=0
timeout 10 build/linux-x64/pocketnt --root "$root" --log "$out/log.txt" -v --no-console 'C:\program.exe' > "$out/output.txt" || status=$?
cat "$out/output.txt"
[[ $status == 42 ]] || { echo "FAIL: exit status $status, not 42"; tail -40 "$out/log.txt"; exit 1; }
echo "PASS: the x64 kernel ran the program"
python3 tests/x64/kernel/many.py build/linux-x64/pocketnt "$root" "$out/many.txt"
echo "PASS: a hundred programs in one session"
