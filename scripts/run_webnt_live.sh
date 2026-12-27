#!/usr/bin/env bash
# Start a trusted Windows program and its loopback-only WebNT browser bridge.
set -euo pipefail
cd "$(dirname "$0")/.."
if [ "$(id -u)" -eq 0 ]; then
    echo "Run as an unprivileged Linux user in an isolated test environment, not root." >&2
    exit 2
fi
root="$(realpath "${1:?usage: scripts/run_webnt_live.sh WINDOWS_ROOT [PROGRAM [ARGS...]]}")"
shift
if [ "$#" -eq 0 ]; then set -- winver.exe; fi
kernel="$(realpath "${WEBNT_KERNEL:-build/kernel-x64/pocketnt}")"
if [ ! -x "$kernel" ] || [ ! -d "$root/Windows/System32" ]; then
    echo "Build the x64 kernel and import a Windows root first." >&2
    exit 2
fi
session="$(mktemp -d "${TMPDIR:-/tmp}/webnt-live.XXXXXXXX")"
touch "$session/input.txt"
export POCKETNT_SCREEN="$session/screen.bmp" POCKETNT_INPUT="$session/input.txt" POCKETNT_SCREEN_SIZE="${POCKETNT_SCREEN_SIZE:-1024x768}" POCKETNT_GPU=0
"$kernel" --root "$root" --no-console --system -v "$@" > "$session/kernel.log" 2>&1 &
guest=$!
python3 scripts/webnt_live.py --frame "$POCKETNT_SCREEN" --input "$POCKETNT_INPUT" --port "${WEBNT_PORT:-8765}" &
bridge=$!
cleanup() {
    kill "$bridge" "$guest" 2>/dev/null || true
    wait "$bridge" "$guest" 2>/dev/null || true
    printf 'Kernel output retained in %s\n' "$session"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
echo "Session: $session; open http://127.0.0.1:${WEBNT_PORT:-8765}/"
wait "$guest"
