#!/usr/bin/env bash
# Where in its source the x64 kernel crashed, from the log of a run of build/linux-x64/pocketnt.
#   scripts/crashes_x64.sh LOG
set -euo pipefail
kernel=$(dirname "$0")/../build/linux-x64/pocketnt
grep -A1 '\[crash\]' "$1" | grep -v '^--$' | while IFS= read -r line; do
    if [[ $line == *' in kernel+'* ]]; then
        grep -oE 'kernel\+[0-9a-f]+' <<< "$line" | sed 's/kernel+/0x/' | xargs addr2line -Cfpe "$kernel" | sed 's/^/    /; s| at .*/kernel/src/| at |'
    else
        echo "$line"
    fi
done || true
