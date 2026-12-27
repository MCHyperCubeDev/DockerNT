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
lines = open(sys.argv[1], errors='replace').read().splitlines()
own = [l for l in lines if not l.startswith('<')]  # of the program, not of what it started
images = sorted({(int(m[2], 16), m[1]) for l in lines if (m := re.search(r'\[image\] .*\\([^\\]+) at ([0-9a-f]+)', l))})
def where(m):
    at = int(m[0], 16)
    below = [i for i in images if i[0] <= at < i[0] + 0x2000000]
    return f'{max(below)[1]}+{at - max(below)[0]:x}' if below else m[0]
def show(some):
    for l in some:
        print('   ', re.sub(r'\b20[0-9a-f]{8}\b', where, l)[:400])
for l in own:
    if re.search(r'\[debug\]|exit status|\] started|\[image\]|not implemented|not supported', l):
        print(l[:240])
crash = next((i for i, l in enumerate(own) if '[exception]' in l), None)
print('--- before', 'the crash' if crash else 'the end')
end = crash + 12 if crash else len(own)
show(l for l in own[max(0, end - 420):end] if l.strip() != '-> 00000000')
print('--- windows it makes')
show(own[j] for i, l in enumerate(own) if 'NtUserCreateWindowEx' in l for j in range(i, min(i + 3, len(own))))
P
done
