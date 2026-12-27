#!/usr/bin/env python3
"""What a process was doing when Linux itself ended it, as it does when it cannot deliver a signal: no handler sees that.
Linux runs this and hands it the core dump, whose beginning is enough:
  sysctl kernel.core_pattern='|/path/to/died_x64.py LOG %p'"""
import re
import struct
import sys

NAMES = 'r15 r14 r13 r12 rbp rbx r11 r10 r9 r8 rax rcx rdx rsi rdi orig_rax rip cs eflags rsp ss fs_base gs_base'.split()
PRSTATUS, SIGINFO = 1, 0x53494749


def notes(core):
    """(type, contents) of the notes. The first PRSTATUS is that of the thread that got the signal."""
    head = core.read(64)
    if head[:4] != b'\x7fELF':
        return
    first, = struct.unpack_from('<Q', head, 32)
    size, count = struct.unpack_from('<HH', head, 54)
    read = head + core.read(max(0, first + size * count - 64))
    kind, _, offset, _, _, length = struct.unpack_from('<IIQQQQ', read, first)
    if kind != 4:
        return
    read += core.read(offset + length - len(read))
    at, end = offset, min(offset + length, len(read))
    while at + 12 <= end:
        name, long, kind = struct.unpack_from('<III', read, at)
        at += 12 + (name + 3 & ~3)
        yield kind, read[at:at + long]
        at += long + 3 & ~3


def main():
    log, pid = open(sys.argv[1], 'a'), sys.argv[2]
    say = lambda *what: print(*what, file=log, flush=True)
    say(f'== process {pid}, {open(f"/proc/{pid}/comm").read().strip()}')
    maps = [(int(m[1], 16), int(m[2], 16), m[0].strip()) for m in re.finditer(r'(\w+)-(\w+) .*', open(f'/proc/{pid}/maps').read())]
    kernel = min((lo for lo, _, line in maps if line.endswith('/pocketnt')), default=0)
    code = [(lo, hi) for lo, hi, line in maps if line.endswith('/pocketnt') and ' r-x' in line]
    in_kernel = lambda at: any(lo <= at < hi for lo, hi in code)
    memory = open(f'/proc/{pid}/mem', 'rb', 0)

    def word(at):
        memory.seek(at)
        return struct.unpack('<Q', memory.read(8))[0]

    regs = None
    for kind, d in notes(sys.stdin.buffer):
        if kind == PRSTATUS and regs is None:
            pending, held = struct.unpack_from('<QQ', d, 16)
            regs = dict(zip(NAMES, struct.unpack_from('<23Q', d, 112)))
            say(f'thread {struct.unpack_from("<I", d, 32)[0]}: signal {struct.unpack_from("<H", d, 12)[0]}, pending {pending:x}, blocked {held:x}')
            say('  ' + ' '.join(f'{name} {value:x}' for name, value in regs.items()))
        elif kind == SIGINFO:
            signal, _, why, _, at = struct.unpack_from('<iiiiQ', d)
            say(f'  siginfo: signal {signal}, code {why}, address {at:x}')
            break
    if not regs:
        return say('  no registers')
    for name in ('rip', 'rsp'):
        near = [i for i, (_, hi, _) in enumerate(maps) if hi > regs[name]][:1]
        for lo, hi, line in maps[max(0, near[0] - 1):near[0] + 2] if near else []:
            say(f'  {name} {"is in" if lo <= regs[name] < hi else "near "} {line}')
    calls = [regs['rip']] if in_kernel(regs['rip']) else []
    try:
        for at in range(regs['rsp'] & ~7, (regs['rsp'] & ~7) + 0x6000, 8):
            v = word(at)
            if in_kernel(v) and len(calls) < 60:
                calls.append(v)
    except (OSError, struct.error):
        say(f'  the stack cannot be read at {at:x}')
    say('  in' + ''.join(f' kernel+{v - kernel:x}' for v in calls))


main()
