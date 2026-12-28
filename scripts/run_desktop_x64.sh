#!/usr/bin/env bash
# Starts Windows' desktop and shows it in a browser. Ends with Ctrl-C.
#   scripts/run_desktop_x64.sh DIR [options of web/desktop/gateway.py]     DIR is what scripts/install_x64.sh made
set -euo pipefail
here=$(cd "$(dirname "$0")/.." && pwd)
cd "$1"
shift
name=${WEBNT_SESSION:-webnt-$$}
mkdir -p out
# Programs draw with the GPU of the computer whose browser is there (web/desktop/gateway.py); WEBNT_GPU=0: never.
[ "${WEBNT_GPU:-}" = 0 ] || export WEBNT_GPU=$name.gpu
env -u WEBNT_PASSWORD -u WEBNT_COOKIE ./pocketnt --root rootfs --log out/desktop.log "${WEBNT_LOG:--v}" --no-console --session "$name" > out/desktop.txt 2>&1 < /dev/null &
kernel=$!
trap 'kill $kernel 2>/dev/null' EXIT
for _ in $(seq 100); do
    grep -q "@$name\$" /proc/net/unix && break
    kill -0 $kernel 2>/dev/null || { cat out/desktop.txt; exit 1; }
    sleep 0.1
done
python3 "$here/web/desktop/gateway.py" "$name" --run pntshell.exe "$@"
