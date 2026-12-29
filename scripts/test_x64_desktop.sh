#!/usr/bin/env bash
# Starts Windows' desktop and programs on it, and takes pictures straight from the kernel, into DIR/out. The desktop is left
# running, with its page at http://127.0.0.1:8080/ (WEBNT_PASSWORD). Needs Pillow.
#   scripts/test_x64_desktop.sh DIR     DIR is what scripts/install_x64.sh made
set -uo pipefail
cd "$(dirname "$0")/.."
dir=$1 failed=0
WEBNT_SESSION=test nohup ./scripts/run_desktop_x64.sh "$dir" --port 8080 > "$dir/out/gateway.txt" 2>&1 &
for _ in $(seq 60); do curl -sfo /dev/null http://127.0.0.1:8080/ && break; sleep 0.5; done
. scripts/lib_x64_pictures.sh
picture desktop --wait 90
# Moved by its caption, away from the corner.
picture notepad --run notepad.exe --wait 45 --settle 4 --input 'm 300 15 0' --input 'm 300 15 1' --input 'm 360 60 1' --input 'm 420 95 1' --input 'm 420 95 0' --input 't Hello from Windows on Linux, without a virtual machine.'
picture explorer --run 'explorer.exe C:\Windows' --wait 45 --settle 8
picture taskmgr --run taskmgr.exe --wait 45 --settle 6
picture sound --run 'rundll32.exe shell32.dll,Control_RunDLL mmsys.cpl' --wait 30 --settle 4
# It would stay in front of what comes next: a dialog has no place on the taskbar.
./scripts/desktop_picture.py test "$dir/out/end.png" --wait 4 --settle 0 --run $'taskkill.exe\t/f\t/im\trundll32.exe' > /dev/null 2>&1
picture volume --run SndVol.exe --title Speakers --wait 30 --settle 4
# The taskbar and Start are the page's: tests/x64/desktop/windows.mjs.
./scripts/crashes_x64.sh "$dir/out/desktop.log"
[[ $failed == 0 ]] || tail -120 "$dir/out/desktop.log" | cut -c1-300
exit $failed
