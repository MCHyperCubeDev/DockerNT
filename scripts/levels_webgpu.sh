#!/usr/bin/env bash
# For now: which level Direct3D gives a GPU that lacks something.
cd "$(dirname "$0")/.."
mkdir -p "$1/rootfs/t" "$1/out"; cp build/guest/x64/gpu.exe "$1/rootfs/t/"; cd "$1"
all="depth32float-stencil8 bgra8unorm-storage texture-compression-bc float32-filterable float32-blendable rg11b10ufloat-renderable texture-formats-tier1 norm16-filterable"
try() { echo "[level] $1: $(POCKETNT_GPU_FEATURES="$2" POCKETNT_GPU_RECORD=/tmp timeout -s KILL 60 ./pocketnt --root rootfs --log out/level.log -v --no-console 'C:\t\gpu.exe' none -v 2>/dev/null < /dev/null | tr '\r\n' '  ')"; }
try all "$all"
for f in $all; do try "without $f" "$(echo " $all " | sed "s/ $f / /")"; done
try "without 32 bits" "$(echo "$all" | sed 's/float32-filterable float32-blendable //')"
try phone "depth32float-stencil8 rg11b10ufloat-renderable"
try nothing " "
true
