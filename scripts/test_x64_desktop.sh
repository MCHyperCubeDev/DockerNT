#!/usr/bin/env bash
# Starts Windows' desktop and programs on it, and takes pictures straight from the kernel, into DIR/out. The desktop is left
# running, with its page at http://127.0.0.1:8080/ (WEBNT_PASSWORD). Needs Pillow.
#   scripts/test_x64_desktop.sh DIR     DIR is what scripts/install_x64.sh made
set -uo pipefail
cd "$(dirname "$0")/.."
dir=$1 failed=0
WEBNT_SESSION=test nohup ./scripts/run_desktop_x64.sh "$dir" --port 8080 > "$dir/out/gateway.txt" 2>&1 &
for _ in $(seq 60); do curl -sfo /dev/null http://127.0.0.1:8080/ && break; sleep 0.5; done
picture() {  # name, options of desktop_picture.py
    local name=$1
    shift
    if ./scripts/desktop_picture.py test "$dir/out/$name.png" "$@"; then echo "PASS  $name"; else echo "FAIL  $name"; failed=1; fi
    [[ -f $dir/out/$name.png ]] || return
    # Into the log as well, so that it alone shows what there was to see.
    python3 - "$dir/out/$name.png" "$name" <<'E' || true
import base64, io, sys, textwrap
from PIL import Image
out = io.BytesIO()
Image.open(sys.argv[1]).save(out, 'JPEG', quality=70)
print(f'[picture {sys.argv[2]}]', *textwrap.wrap(base64.b64encode(out.getvalue()).decode(), 4000), f'[end of {sys.argv[2]}]', sep='\n')
E
}
picture desktop --wait 90
# Moved by its caption, away from the corner.
picture notepad --run notepad.exe --wait 45 --settle 4 --input 'm 300 15 0' --input 'm 300 15 1' --input 'm 360 60 1' --input 'm 420 95 1' --input 'm 420 95 0' --input 't Hello from Windows on Linux, without a virtual machine.'
picture explorer --run 'explorer.exe C:\Windows' --wait 45 --settle 8
picture taskmgr --run taskmgr.exe --wait 45 --settle 6
picture start --settle 0 --input 'k 91 1' --input 'k 91 0'
./scripts/crashes_x64.sh "$dir/out/desktop.log"
[[ $failed == 0 ]] || tail -120 "$dir/out/desktop.log" | cut -c1-300
exit $failed
