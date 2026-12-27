#!/usr/bin/env bash
# Looks at the desktop that docker/webnt.sh or webnt.ps1 started: opens programs, takes pictures into the folder OUT, and says
# how much space and memory it takes. Needs Pillow.
#   scripts/test_docker.sh OUT
set -uo pipefail
cd "$(dirname "$0")/.." || exit
out=$1 failed=0
mkdir -p "$out"
docker cp -q scripts/desktop_picture.py webnt:/opt/webnt/scripts/ || exit 1
picture() {  # name, options of desktop_picture.py
    local name=$1
    shift
    if docker exec webnt python3 /opt/webnt/scripts/desktop_picture.py webnt "/data/out/$name.png" "$@"; then echo "PASS  $name"; else echo "FAIL  $name"; failed=1; fi
    docker cp -q "webnt:/data/out/$name.png" "$out/" || return
    python3 - "$out/$name.png" "$name" <<'P' || true
import base64, io, sys, textwrap
from PIL import Image
out = io.BytesIO()
Image.open(sys.argv[1]).save(out, 'JPEG', quality=70)
print(f'[picture {sys.argv[2]}]', *textwrap.wrap(base64.b64encode(out.getvalue()).decode(), 4000), f'[end of {sys.argv[2]}]', sep='\n')
P
}
picture desktop --wait 120
picture notepad --run notepad.exe --wait 45 --settle 4 --input 't Hello from Docker'
picture explorer --run 'explorer.exe C:\Windows' --wait 45 --settle 8
picture cmd --run 'cmd.exe /k ver & whoami' --wait 30 --settle 6
docker stats --no-stream --format 'memory {{.MemUsage}}, {{.PIDs}} threads' webnt
docker exec webnt du -sm /data /data/rootfs
docker cp -q webnt:/data/out/desktop.log "$out/"
docker cp -q webnt:/data/install.txt "$out/"
grep -c '^skipped' "$out/install.txt" | sed 's/$/ files skipped/'
grep '^skipped' "$out/install.txt" | head -20
grep -E 'memory failed|\[crash\]' "$out/desktop.log" | sort | uniq -c | head
[[ $failed == 0 ]] || tail -120 "$out/desktop.log" | cut -c1-300
exit $failed
