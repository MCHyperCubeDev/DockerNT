#!/usr/bin/env bash
# Plays and records by every way Windows has under the x64 kernel (tests/guest/src/sound.cpp), checks what is to be
# heard, and that the services for sound run (soundservice.cpp).
# Leaves C:\t\tone.exe there for tests/x64/desktop/windows.mjs. Needs zig.
#   scripts/test_x64_sound.sh DIR     DIR is what scripts/install_x64.sh made
set -euo pipefail
cd "$(dirname "$0")/.."
dir=$(realpath "$1")
mkdir -p "$dir/rootfs/t"
zig c++ -target x86_64-windows-gnu -O1 -s -w -fno-exceptions -fno-rtti -o "$dir/rootfs/t/sound.exe" tests/guest/src/sound.cpp \
    -lole32 -lwinmm -luser32 -lmf -lmfplat -lmfuuid -ldsound -ldxguid -luuid
zig c++ -target x86_64-windows-gnu -O2 -s -Wall -fno-exceptions -fno-rtti -municode -Wl,--subsystem,windows \
    -o "$dir/rootfs/t/tone.exe" tests/x64/desktop/tone.cpp -lwinmm
zig c++ -target x86_64-windows-gnu -O1 -s -w -fno-exceptions -fno-rtti -o "$dir/rootfs/t/soundservice.exe" tests/guest/src/soundservice.cpp -ladvapi32
rm -f "$dir"/rootfs/t/*.pdb
want=$(tr -d '\r' < tests/guest/sound.expected | grep -v '^\[\?exit')
want_service=$(tr -d '\r' < tests/guest/soundservice.expected | grep -v '^\[\?exit')
cd "$dir"
status=0
POCKETNT_SOUND=$dir/out/sound.wav timeout -s KILL 90 ./pocketnt --root rootfs --log out/sound.log -v --no-console 'C:\t\sound.exe' \
    > out/sound.txt 2> out/sound.err < /dev/null || status=$?
tr -d '\r' < out/sound.txt
if [[ $status != 0 ]] || ! diff <(echo "$want") <(tr -d '\r' < out/sound.txt); then
    echo "FAIL  sound (exit $status)"
    tail -c 1500 out/sound.err
    tail -80 out/sound.log | cut -c1-300
    exit 1
fi
python3 - out/sound.wav <<'P'
import array, sys, wave
with wave.open(sys.argv[1]) as f:
    seconds, samples = f.getnframes() / f.getframerate(), array.array('h', f.readframes(f.getnframes()))
heard = sum(1 for v in samples if v) / 2 / 48000
print(f'{seconds:.1f} seconds, of which {heard:.1f} are not silent; the loudest sample is {max(map(abs, samples), default=0)}')
sys.exit(heard < 4)  # six ways to play a second each; a sine passes zero, too
P
echo "PASS  sound (exit $status)"
timeout -s KILL 90 ./pocketnt --root rootfs --log out/soundservice.log -v --no-console 'C:\t\soundservice.exe' > out/soundservice.txt 2>&1 < /dev/null || true
tr -d '\r' < out/soundservice.txt
if ! diff <(echo "$want_service") <(tr -d '\r' < out/soundservice.txt); then
    echo "FAIL  the sound services"
    grep -iE 'audio|svchost|not found|crash|violation' out/soundservice.log | tail -60 | cut -c1-300
    exit 1
fi
echo "PASS  the sound services"
