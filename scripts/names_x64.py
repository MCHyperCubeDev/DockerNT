#!/usr/bin/env python3
"""The lines of a kernel log that have addresses of code in them, with the exported names those are behind.   names_x64.py LOG ROOT"""
import bisect
import re
import struct
import sys
from pathlib import Path


def exports(data):
    """[(rva, name)] of a PE file, sorted, and its size in memory."""
    at = lambda fmt, o: struct.unpack_from('<' + fmt, data, o)
    pe, = at('I', 0x3C)
    count, options = at('H', pe + 6)[0], at('H', pe + 20)[0]
    head = pe + 24
    size, = at('I', head + 56)
    table, = at('I', head + (112 if at('H', head)[0] == 0x20B else 96))
    sections = [at('4I', head + options + 40 * i + 8) for i in range(count)]
    offset = lambda rva: next((rva - va + raw for _, va, length, raw in sections if va <= rva < va + length), 0)
    if not table:
        return [], size
    names, functions, strings, ordinals = at('4I', offset(table) + 24)[0], *at('3I', offset(table) + 28)
    found = []
    for i in range(names):
        name = offset(at('I', offset(strings) + 4 * i)[0])
        found.append((at('I', offset(functions) + 4 * at('H', offset(ordinals) + 2 * i)[0])[0], data[name:data.index(b'\0', name)].decode()))
    return sorted(found), size


def main(log, root):
    lines = Path(log).read_text(errors='replace').splitlines()
    images = {}
    for line in lines:  # those of the first process that says so, which is enough where all have them at the same address
        for path, at in re.findall(r'(?:\[image\] \\\?\?\\|\[boot\] )[Cc]:(\S.*?) at ([0-9a-f]+)', line):
            images.setdefault(int(at, 16), path)
        for at in re.findall(r'a 32-bit program, its ntdll at ([0-9a-f]+)', line):
            images[int(at, 16)] = r'\Windows\SysWOW64\ntdll.dll'
        for at in re.findall(r'\[boot\].*, ntdll at ([0-9a-f]+)', line):
            images[int(at, 16)] = r'\Windows\System32\ntdll.dll'
    known = {}
    for base, path in images.items():
        at = Path(root)
        for part in path.strip('\\').split('\\'):  # Linux minds the case
            at = next((f for f in at.iterdir() if f.name.lower() == part.lower()), None) if at and at.is_dir() else None
        if at:
            known[base] = (path.rsplit('\\', 1)[-1], *exports(at.read_bytes()))

    def named(match):
        address = int(match[0], 16)
        for base, (name, functions, size) in known.items():
            if base <= address < base + size:
                i = bisect.bisect(functions, (address - base, '\x7f')) - 1
                where = f'{functions[i][1]}+{address - base - functions[i][0]:x}' if i >= 0 else f'{address - base:x}'
                return f'{match[0]}({name}!{where})'
        return match[0]
    for line in lines:
        if re.search(r'terminating with|hard error|backtrace|access violation|fastfail|general protection', line):
            print(re.sub(r'\b[0-9a-f]{5,}\b', named, line)[:3000])


main(*sys.argv[1:])
