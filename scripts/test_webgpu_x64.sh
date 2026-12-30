#!/usr/bin/env bash
# Draws the scenes of tests/guest/src/gpu.cpp with WARP and with WebGPU, and compares them.
#   scripts/test_webgpu_x64.sh --build         builds the program
#   scripts/test_webgpu_x64.sh --live DIR TOOLS   draws them in a browser, and windows on the desktop. TOOLS has node_modules/playwright
#   scripts/test_webgpu_x64.sh --tabs DIR TOOLS   Edge and Chrome with each window in a tab of the browser; needs ffmpeg
#   scripts/test_webgpu_x64.sh --traffic DIR TOOLS   how much Chrome and Edge make the server send, and whether they show; needs ffmpeg
#   scripts/test_webgpu_x64.sh --webgl DIR TOOLS   whether pages of Edge and Chrome keep WebGL when the GPU was lost
#   scripts/test_webgpu_x64.sh --video DIR TOOLS   how videos are seen from far away, of a small server; needs ffmpeg and sudo
#   scripts/test_webgpu_x64.sh --record DIR    writes down what it asks the GPU for, into the output as base64, for
#                                              pntgpu --replay (driver/webgpu/main.cpp). DIR is what scripts/install_x64.sh made
set -euo pipefail
cd "$(dirname "$0")/.."
case $1 in
--build)
    mkdir -p build/guest/x64
    zig c++ -target x86_64-windows-gnu -O1 -s -w -fno-exceptions -fno-rtti -o build/guest/x64/gpu.exe tests/guest/src/gpu.cpp -ld3d11 -ld3dcompiler_47 -ldxguid
    zig c++ -target x86_64-windows-gnu -O1 -s -w -fno-exceptions -fno-rtti -o build/guest/x64/layers.exe tests/guest/src/layers.cpp -ld3d11 -ldxgi -ldcomp -luser32 -lgdi32 -ldxguid
    zig c++ -target x86_64-windows-gnu -O1 -s -w -fno-exceptions -fno-rtti -o build/guest/x64/pieces.exe tests/guest/src/pieces.cpp -ld3d11 -ldcomp -luser32 -ldxguid
    zig c++ -target x86_64-windows-gnu -O1 -s -w -fno-exceptions -fno-rtti -o build/guest/x64/decode.exe tests/guest/src/decode.cpp -ld3d11 -ldxguid
    ;;
--live | --tabs | --traffic | --video | --webgl | --why)
    dir=$(realpath "$2") tools=$(realpath "$3") work=tests/x64/webgpu
    mkdir -p "$dir/rootfs/t" "$dir/out"
    cp build/guest/x64/{gpu,layers,pieces,decode}.exe "$dir/rootfs/t/"
    export WEBNT_COOKIE=for-this-test WEBNT_SESSION=test WEBNT_LOG=-v WEBNT_GPU_TRAFFIC=1
    if [ "$1" = --video ]; then  # a group for the processor's time, which video.mjs limits
        export CGROUP=/sys/fs/cgroup/webnt
        echo +cpu | sudo tee /sys/fs/cgroup/cgroup.subtree_control > /dev/null
        sudo mkdir -p $CGROUP
    fi
    ours=$PWD
    if [ "$1" = --webgl ] || [ "$1" = --why ]; then  # with what the GPUs of many phones have: Direct3D asks for more, and must be there in full
        ours=$(mktemp -d)
        cp -r scripts web "$ours/"
        ln -s "$PWD/build" "$ours/build"
        sed -i -z "s/const WANTED = \[[^]]*\]/const WANTED = ['depth32float-stencil8', 'indirect-first-instance', 'rg11b10ufloat-renderable']/" "$ours/web/desktop/gpu.js"
        ! cmp -s web/desktop/gpu.js "$ours/web/desktop/gpu.js"
    fi
    setsid bash -c '[ -z "${CGROUP:-}" ] || echo $$ | sudo tee $CGROUP/cgroup.procs > /dev/null; exec "$1"/scripts/run_desktop_x64.sh "$2" --port 8123' - "$ours" "$dir" > "$dir/out/gateway.txt" 2>&1 &
    desktop=$!
    # All of it, the programs and the gateway too: a session lives as long as any of its processes.
    trap 'kill -KILL -- -$desktop 2>/dev/null || true; wait $desktop 2>/dev/null || true; for _ in $(seq 50); do grep -q "@test\$" /proc/net/unix || break; sleep 0.1; done' EXIT
    for _ in $(seq 100); do grep -q 8123/ "$dir/out/gateway.txt" && break; sleep 0.2; done
    [ "$1" != --live ] || timeout 60 python3 $work/away.py "$dir/pntgpu"
    # What /login would have given: Gateway.pass_until.
    cookie=$(python3 -c 'import hmac, sys, time; end = str(int(time.time()) + 7200); print(end + "." + hmac.new(sys.argv[1].encode(), end.encode(), "sha256").hexdigest())' "$WEBNT_COOKIE")
    code=0
    (cd "$tools" && DIR=$dir node "$OLDPWD/$work/${1#--}.mjs" http://127.0.0.1:8123/ "$cookie") || code=$?
    echo '--- the gateway'
    grep -v "^password:" "$dir/out/gateway.txt" | tail -20 || true
    echo '--- the kernel'
    grep -a traffic "$dir/out/desktop.log" | cut -c1-250 | tail -150 || true
    grep -aE '\[gpu\]|type=gpu-process|\[exception\] unh|\[crash\]' "$dir/out/desktop.log" | grep -av arena | cut -c1-200 | tail -60 || true
    grep -aE '887a|pntd3d|\[gpu\]|dxgk|died|crash|terminating' "$dir/out/desktop.log" | cut -c1-300 | sort | uniq -c | sort -nr | head -60 || true
    exit $code
    ;;
--record)
    dir=$2
    mkdir -p "$dir/rootfs/t" "$dir/out/recorded"
    cp build/guest/x64/gpu.exe "$dir/rootfs/t/"
    cd "$dir"
    # What Direct3D makes of GPUs that lack something.
    base='depth32float-stencil8 bgra8unorm-storage texture-compression-bc float32-filterable float32-blendable rg11b10ufloat-renderable'
    try() {
        echo "[device] $1 samples, $2: $(POCKETNT_GPU_SAMPLES=$1 POCKETNT_GPU_FEATURES="$base $2" POCKETNT_GPU_RECORD=/tmp timeout -s KILL 60 \
            ./pocketnt --root rootfs --log out/device.log -v --no-console 'C:\t\gpu.exe' none -v 2>/dev/null < /dev/null | tr '\r\n' '  ')"
    }
    try 4 'texture-formats-tier1 norm16-filterable'
    try 12 'texture-formats-tier1 norm16-filterable'
    try 14 'texture-formats-tier1 norm16-filterable'
    try 4 ''
    try 12 ''
    grep -aE '887a0020|pntd3d|d3d11|ERROR|dxgk|gpu' out/device.log | tail -40 | cut -c1-300 || true
    POCKETNT_GPU_RECORD=$PWD/out/recorded timeout -s KILL 300 ./pocketnt --root rootfs --log out/gpu.log -v --no-console 'C:\t\gpu.exe' -v > out/gpu.txt 2>&1 < /dev/null || true
    cat out/gpu.txt
    ls -l out/recorded
    mv rootfs/gpu-*-warp.raw out/recorded/ 2>/dev/null || true
    tar -cJf out/recorded.tar.xz -C out recorded
    ls -l out/recorded.tar.xz
    echo '[recorded]'
    base64 -w 8000 out/recorded.tar.xz
    echo '[end of recorded]'
    ;;
esac
