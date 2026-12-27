#!/usr/bin/env bash
# Builds pntd3d.dll, the Direct3D driver Windows loads for the phone's GPU, with zig (which has the
# Windows headers and import libraries). It goes into Windows/System32 of the root filesystem.
set -euo pipefail
cd "$(dirname "$0")/.."
command -v zig >/dev/null || { echo "zig is not installed" >&2; exit 1; }
mkdir -p build/guest
# Each is made twice: x64 programs load the ones with 64 in their names.
for cpu in aarch64 x86_64; do
to=$([[ $cpu = x86_64 ]] && echo 64 || true)
zig c++ -target $cpu-windows-gnu -O2 -s -fno-exceptions -fno-rtti -shared \
    -Wall -Wno-unused-parameter -Wno-missing-field-initializers -Wno-cast-function-type -Wno-pragma-pack \
    -o build/guest/pntd3d$to.dll driver/umd/*.cpp -luser32 -lntdll
rm -f build/guest/pntd3d$to.lib build/guest/pntd3d$to.pdb
echo "[driver] build/guest/pntd3d$to.dll"
# pntaudio.dll, the audio library programs find where Windows' own would need a sound card's driver.
zig c++ -target $cpu-windows-gnu -std=c++20 -O2 -s -fno-exceptions -fno-rtti -fms-extensions -shared \
    -Wall -Wno-unused-parameter -Wno-missing-field-initializers \
    -o build/guest/pntaudio$to.dll driver/audio/*.cpp driver/audio/pntaudio.def -lole32 -luser32 -ladvapi32
rm -f build/guest/pntaudio$to.lib build/guest/pntaudio$to.pdb
echo "[driver] build/guest/pntaudio$to.dll"
done
