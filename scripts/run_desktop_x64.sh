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
# What the page /settings keeps (web/desktop/settings.py).
export WEBNT_SETTINGS=$PWD/settings.json
# The folder whose files the page lists, sends and takes (web/desktop/files.py).
export WEBNT_ROOT=$PWD/rootfs WEBNT_FILES=$PWD/rootfs/Users/user/Downloads
kernel='' gateway=''
trap 'kill $kernel $gateway 2>/dev/null || true' EXIT
# Windows ends with 75 when it is to be restarted (Start, Restart): then both begin again. After a shut down the page stays and
# offers to turn it on: the gateway ends with 75 then.
while :; do
    for _ in $(seq 100); do  # the programs of the Windows that has ended may take a moment
        grep -q "@$name\$" /proc/net/unix || break
        sleep 0.1
    done
    zone=$(python3 "$here/web/desktop/settings.py" "$WEBNT_SETTINGS" zone) || zone=''
    env -u WEBNT_PASSWORD -u WEBNT_ADMIN_PASSWORD -u DOCKERNT_ADMIN_PASSWORD -u WEBNT_COOKIE -u WEBNT_TURN_KEY -u WEBNT_TURN -u DOCKERNT_PASSWORD -u DOCKERNT_TURN_KEY -u DOCKERNT_TURN ${zone:+-u POCKETNT_ZONE "TZ=$zone"} ./pocketnt --root rootfs --log out/desktop.log "${WEBNT_LOG:--v}" --no-console --session "$name" > out/desktop.txt 2>&1 < /dev/null &
    kernel=$!
    for _ in $(seq 100); do
        grep -q "@$name\$" /proc/net/unix && break
        kill -0 $kernel 2>/dev/null || { cat out/desktop.txt; exit 1; }
        sleep 0.1
    done
    python3 "$here/web/desktop/gateway.py" "$name" --run pntshell.exe "$@" &
    gateway=$!
    export WEBNT_AGAIN=1  # for the next one: somebody has been here
    wait -n $kernel $gateway || true
    sleep 0.2
    if kill -0 $gateway 2>/dev/null; then  # Windows has ended
        ended=0
        wait $kernel || ended=$?
        if ((ended == 75)); then
            echo "Windows restarts."
            kill $gateway
            wait $gateway || true
            continue
        fi
    fi
    ended=0
    wait $gateway || ended=$?  # it stays, and says that Windows has ended
    ((ended == 75)) || exit $ended
    echo "Windows is turned on again."
    # Who was quick has asked while the old one was still ending.
    for _ in $(seq 100); do
        kill -0 $kernel 2>/dev/null || break
        sleep 0.1
    done
    kill -9 $kernel 2>/dev/null || true
done
