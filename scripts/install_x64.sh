#!/usr/bin/env bash
# Makes DIR/rootfs from an official Windows 11 x64 image, with our shell and drivers, and puts the kernel next to it.
#   scripts/install_x64.sh IMAGE DIR [--edge]
set -euo pipefail
image=$(realpath "$1") to=$2
cd "$(dirname "$0")/.."
mkdir -p "$to/out"
cp build/linux-x64/pocketnt build/linux-x64/pntsound build/linux-x64/pntsetup build/linux-x64/pntgpu "$to/"
edition=$("$to/pntsetup" list "$image" | awk -F'\t' '$2 == "Professional" && $5 == "9" && $7 == "Client" && !n++ { print $1 }')
[[ -n $edition ]] || { echo "no Professional edition for x64 in $image" >&2; exit 1; }
"$to/pntsetup" install "$image" "$edition" "$to/rootfs" "${@:3}" | tail -1
system="$to/rootfs/Windows/System32"
cp build/guest/x64/pntshell.exe "$system/"
cp build/guest/pntaudio64.dll "$system/pntaudio.dll"
cp build/guest/pntd3d64.dll "$system/pntd3d.dll"
narrow="$to/rootfs/Windows/SysWOW64"  # what 32-bit programs find where the others find System32
cp build/guest/x64/pntshell.exe "$narrow/"
cp build/guest/pntaudio32.dll "$narrow/pntaudio.dll"
cp build/guest/pntd3d32.dll "$narrow/pntd3d.dll"
