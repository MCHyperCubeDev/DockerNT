#!/usr/bin/env bash
# Puts Google's Chrome for x64 into DIR/rootfs.
#   scripts/get_x64_chrome.sh DIR
# It comes from Google's installer for companies, and is unpacked, not installed: no updater, nothing in the registry.
set -uo pipefail
dir=$1
to="$dir/rootfs/Program Files/Google/Chrome/Application"
if [[ ! -f $to/chrome.exe ]]; then
    work=$(mktemp -d)
    curl -fsSL --retry 3 -o "$work/chrome.msi" https://dl.google.com/chrome/install/googlechromestandaloneenterprise64.msi || exit 1
    # Archives in archives, down to the one that has the program.
    for _ in 1 2 3 4 5 6; do
        exe=$(find "$work" -name chrome.exe -path '*Chrome-bin*' | head -1)
        [[ -n $exe ]] && break
        while IFS= read -r -d '' f; do
            7z x -y -bd -o"$f.d" "$f" >/dev/null 2>&1
            rm -f "$f"
        done < <(find "$work" -type f -size +20M -print0)
    done
    [[ -n $exe ]] || { echo 'no chrome.exe in the installer'; find "$work" -type f -size +1M | head -30; exit 1; }
    mkdir -p "$to"
    cp -r "$(dirname "$exe")/." "$to/"
    rm -rf "$work"
fi
echo "Chrome $(cd "$to" && ls -d [0-9]*.*/ | tr -d /)"
