"""For now: where a division by nought in dxgi.dll gets its divisor from."""
import re
import subprocess
import sys

file = sys.argv[1]
names = {}
tables = subprocess.run(['objdump', '-p', file], capture_output=True, text=True).stdout
base = int(re.search(r'ImageBase\s+(\w+)', tables)[1], 16)
import struct
d = open(file, 'rb').read()
pe = struct.unpack_from('<I', d, 60)[0]
count, opt = struct.unpack_from('<H', d, pe + 6)[0], pe + 24
sections = [struct.unpack_from('<4I', d, opt + struct.unpack_from('<H', d, pe + 20)[0] + 40 * i + 8) for i in range(count)]
at = lambda rva: next(rva - v + raw for size, v, _, raw in sections if v <= rva < v + max(size, 1))
text = lambda rva: d[at(rva):d.index(b'\0', at(rva))].decode()
for kind, step in ((1, 20), (13, 32)):  # imports, delayed ones
    p = struct.unpack_from('<I', d, opt + 112 + 8 * kind)[0]
    while p and any(d[at(p):at(p) + step]):
        lookup, first = (struct.unpack_from('<I', d, at(p))[0], struct.unpack_from('<I', d, at(p) + 16)[0]) if kind == 1 else (struct.unpack_from('<I', d, at(p) + 16)[0], struct.unpack_from('<I', d, at(p) + 12)[0])
        i = 0
        while (v := struct.unpack_from('<Q', d, at(lookup) + 8 * i)[0]):
            names[base + first + 8 * i] = text(v + 2) if v < 1 << 63 else f'#{v & 0xffff}'
            i += 1
        p += step
code = [l for l in subprocess.run(['objdump', '-d', '--no-show-raw-insn', file], capture_output=True, text=True).stdout.split('\n') if re.match(r'\s+\w+:\t', l)]
def named(l):
    m = re.search(r'# 0x(\w+)', l)
    return l.strip() + (f'   <{names[int(m[1], 16)]}>' if m and int(m[1], 16) in names else '')
def show(i, before, after):
    print('\n'.join(named(l) for l in code[max(0, i - before):i + after]))
divs = [i for i, l in enumerate(code) if re.search(r'div\w*\s+0x608\(', l)]
print(len(names), 'names,', len(divs), 'divisions')
for i in divs:
    print('== it'); show(i, 60, 12)
for i, l in enumerate(code):
    if re.search(r'mov\w*\s+[%$]\w+,0x608\(', l):
        print('== written'); show(i, 45, 4)
