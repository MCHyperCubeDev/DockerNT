#!/usr/bin/env bash
# Draws the scenes of tests/guest/src/gpu.cpp with WARP and with WebGPU, and compares them.
#   scripts/test_webgpu_x64.sh --build         builds the program
#   scripts/test_webgpu_x64.sh --record DIR    writes down what it asks the GPU for, into the output as base64, for
#                                              pntgpu --replay (driver/webgpu/main.cpp). DIR is what scripts/install_x64.sh made
set -euo pipefail
cd "$(dirname "$0")/.."
case $1 in
--build)
    mkdir -p build/guest/x64
    zig c++ -target x86_64-windows-gnu -O1 -s -w -fno-exceptions -fno-rtti -o build/guest/x64/gpu.exe tests/guest/src/gpu.cpp -ld3d11 -ld3dcompiler_47 -ldxguid
    ;;
--record)
    dir=$2
    mkdir -p "$dir/rootfs/t" "$dir/out/recorded"
    cp build/guest/x64/gpu.exe "$dir/rootfs/t/"
    cd "$dir"
    POCKETNT_GPU_RECORD=$PWD/out/recorded timeout -s KILL 300 ./pocketnt --root rootfs --log out/gpu.log -v --no-console 'C:\t\gpu.exe' -v > out/gpu.txt 2>&1 < /dev/null || true
    tail -30 out/gpu.txt
    grep -aE '\[gpu\]|\[pntd3d\]' out/gpu.log | head -20
    ls -l out/recorded
    tar -cJf out/recorded.tar.xz -C out recorded -C ../rootfs $(cd rootfs && ls | grep -aE '^gpu-.*-warp\.raw$' | tr '\n' ' ')
    ls -l out/recorded.tar.xz
    echo '[recorded]'
    base64 -w 8000 out/recorded.tar.xz
    echo '[end of recorded]'
    ;;
esac
