#!/usr/bin/env bash
# What the Control Panel's sound page and the volume mixer ask our audio library for, and where they end if they crash.
#   scripts/panels_x64.sh DIR     DIR is what scripts/install_x64.sh made
set -uo pipefail
cd "$1"
for name in SndVol mmsys; do
    program=(SndVol.exe)
    [[ $name == mmsys ]] && program=(rundll32.exe 'shell32.dll,Control_RunDLL' mmsys.cpl)
    timeout -s KILL 25 ./pocketnt --root rootfs --log "out/$name.log" -vv --no-console "${program[@]}" > /dev/null 2>&1 < /dev/null
    echo "=== $name (exit $?), $(wc -l < "out/$name.log") lines"
    python3 - "out/$name.log" <<'P'
import re, sys
images, shown = [], 0
lines = open(sys.argv[1], errors='replace').read().splitlines()
def where(m):
    at = int(m[0], 16)
    below = [i for i in images if i[0] <= at < i[0] + 0x4000000]
    return f'{max(below)[1]}+{at - max(below)[0]:x}' if below else m[0]
for i, line in enumerate(lines):
    if m := re.search(r'\[image\] .*\\([^\\]+) at ([0-9a-f]+)', line):
        images.append((int(m[2], 16), m[1]))
        if re.search('audio|snd|mmsys|devobj|mmdev|devices', m[1], re.I):
            print(line[:200])
    elif '[debug]' in line or 'exit status' in line or 'started' in line:
        print(line[:300])
    elif '[exception]' in line and shown < 6:
        shown += 1
        for l in lines[max(0, i - 12):i + 12]:
            print('   ', re.sub(r'\b20[0-9a-f]{8}\b', where, l)[:700])
P
done
