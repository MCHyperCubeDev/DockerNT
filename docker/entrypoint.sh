#!/usr/bin/env bash
set -euo pipefail
cd /opt/webnt
if [[ "$(uname -m)" != x86_64 ]]; then echo "WebNT requires native AMD64 Linux" >&2; exit 1; fi
mkdir -p /data/pnt/out
if [[ ! -f /data/pnt/rootfs/Windows/System32/ntdll.dll ]]; then
    if [[ "${WEBNT_DOWNLOAD_WINDOWS:-0}" != 1 ]]; then
        echo "Place an imported installation in /data/pnt or set WEBNT_DOWNLOAD_WINDOWS=1 to fetch official media. An appropriate Windows license is required." >&2
        exit 2
    fi
    esd="$(python3 scripts/test_x64_media.py --work /data/media --fetch-only | tail -1)"
    scripts/install_x64.sh "$esd" /data/pnt
fi
# The gateway refuses a non-loopback bind without TLS. Never weaken this.
exec scripts/run_desktop_x64.sh /data/pnt "$@"
