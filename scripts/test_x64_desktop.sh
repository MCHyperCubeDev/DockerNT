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
before=$failed
picture sound --run 'rundll32.exe shell32.dll,Control_RunDLL mmsys.cpl' --wait 30 --settle 4
picture volume --run SndVol.exe --wait 30 --settle 4
if [[ $failed != "$before" ]]; then  # what the two did
    for module in mmsys.cpl SndVol.exe; do
        process=$(grep -aioE "^<[0-9]+>.*$module" "$dir/out/desktop.log" | grep -oE '^<[0-9]+>' | tail -1)
        [[ -n $process ]] && grep -aF "$process" "$dir/out/desktop.log" | tail -150 | cut -c1-240
    done
fi
picture services --run 'mmc.exe services.msc' --wait 45 --settle 12 --input 'k 9 1' --input 'k 9 0' --input 't Windows Audio'
picture start --settle 0 --input 'k 91 1' --input 'k 91 0'
./scripts/crashes_x64.sh "$dir/out/desktop.log"
[[ $failed == 0 ]] || tail -120 "$dir/out/desktop.log" | cut -c1-300
exit $failed
