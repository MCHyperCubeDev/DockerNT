#!/usr/bin/env bash
# Looks at the desktop that launch/dockernt.sh or dockernt.ps1 started: opens programs, takes pictures into the folder OUT, and says
# how much space and memory it takes. Needs Pillow.
#   scripts/test_docker.sh OUT
set -uo pipefail
cd "$(dirname "$0")/.." || exit
out=$1 data=${2:-} failed=0
mkdir -p "$out"
if [[ $data ]]; then
    at() { "$@"; }
    get() { cp "$1" "$out/"; }
    app=$data/app
    cp scripts/desktop_picture.py "$app/scripts/"
else
    at() { docker exec webnt "$@"; }
    get() { docker cp -q "webnt:$1" "$out/"; }
    data=/data app=/opt/webnt
    docker cp -q scripts/desktop_picture.py webnt:$app/scripts/ || exit 1
fi
picture() {  # name, options of desktop_picture.py
    local name=$1
    shift
    if at python3 "$app/scripts/desktop_picture.py" webnt "$data/out/$name.png" "$@"; then echo "PASS  $name"; else echo "FAIL  $name"; failed=1; fi
    get "$data/out/$name.png" || return
    python3 - "$out/$name.png" "$name" <<'P' || true
import base64, io, sys, textwrap
from PIL import Image
out = io.BytesIO()
Image.open(sys.argv[1]).save(out, 'JPEG', quality=70)
print(f'[picture {sys.argv[2]}]', *textwrap.wrap(base64.b64encode(out.getvalue()).decode(), 4000), f'[end of {sys.argv[2]}]', sep='\n')
P
}
picture desktop --wait 120
picture notepad --run notepad.exe --wait 45 --settle 4 --input 't Hello from WebNT'
picture explorer --run 'explorer.exe C:\Windows' --wait 45 --settle 8
picture taskmgr --run taskmgr.exe --wait 45 --settle 6
picture edge --run $'C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe\t--no-first-run\thttps://example.com/' \
    --title 'Example Domain' --wait 90 --settle 6
[[ $data != /data ]] || docker stats --no-stream --format 'memory {{.MemUsage}}, {{.PIDs}} threads' webnt
at du -sm "$data" "$data/rootfs"
get "$data/out/desktop.log"
get "$data/install.txt"
grep -c '^skipped' "$out/install.txt" | sed 's/$/ files skipped/'
grep '^skipped' "$out/install.txt" | head -20
grep -E 'memory failed|\[crash\]' "$out/desktop.log" | sort | uniq -c | head
[[ $failed == 0 ]] || tail -120 "$out/desktop.log" | cut -c1-300
exit $failed
