"""Where the threads of a program that hangs are, in the kernel and behind it in the program. For gdb:
  scripts/stuck_x64.sh NAME        every process of that name"""
import re
import struct

import gdb

PROGRAM = {name: 40 + 8 * at for name, at in (('rdi', 8), ('rdx', 12), ('rax', 13), ('rsp', 15), ('rip', 16), ('r10', 2), ('r8', 0), ('r9', 1))}
MOST = 24  # callers in the program

for line in ('set pagination off', 'set confirm off', 'set print frame-arguments scalars', 'set print entry-values no',
             'set backtrace limit 30'):
    gdb.execute(line)
process = gdb.selected_inferior()


def maps():
    first, out = {}, []
    for line in open(f'/proc/{process.pid}/maps'):
        m = re.match(r'(\w+)-(\w+) (\S+) (\w+) \S+ \S+\s*(.*)', line)
        lo, hi, name = int(m[1], 16), int(m[2], 16), m[5]
        if name:
            first.setdefault(name, lo - int(m[4], 16))
        out.append((lo, hi, 'x' in m[3], name))
    return first, out


first, areas = maps()


def image(name):
    """What the image itself says it is called: the files images are kept in have other names."""
    try:
        base = first[name]
        read = lambda at, form: struct.unpack(form, bytes(process.read_memory(base + at, struct.calcsize(form))))[0]
        if read(0, '<H') != 0x5A4D:
            raise ValueError
        exports = read(read(0x3C, '<I') + 0x18 + 0x70, '<I')
        at = read(exports + 12, '<I')
        return bytes(process.read_memory(base + at, 40)).split(b'\0')[0].decode('ascii')
    except (gdb.MemoryError, ValueError, struct.error):
        return name.rsplit('/', 1)[-1]


called = {name: image(name) for name in {name for _, _, code, name in areas if code and name}}


def place(at):
    for lo, hi, code, name in areas:
        if lo <= at < hi:
            return f'{called[name]}+{at - first[name]:x}' if code and name else f'{at:x}' if code else None


def program(uc):
    """The registers of the system call, and what on the program's stack looks like a return address."""
    regs = {name: struct.unpack('<Q', bytes(process.read_memory(uc + at, 8)))[0] for name, at in PROGRAM.items()}
    print(f'  service {regs["rax"]:x}({regs["r10"]:x}, {regs["rdx"]:x}, {regs["r8"]:x}, {regs["r9"]:x}) at {place(regs["rip"])}')
    found = []
    for at in range(regs['rsp'], regs['rsp'] + 0x3000, 8):
        try:
            v = struct.unpack('<Q', bytes(process.read_memory(at, 8)))[0]
            where = place(v)
            if not where:
                continue
            before = bytes(process.read_memory(v - 7, 7))
        except gdb.MemoryError:
            if at & 0xFFF == 0:
                break
            continue
        if before[2] == 0xE8 or before[1:3] == b'\xff\x15' or (before[5] == 0xFF and before[6] & 0xF8 == 0xD0) or \
                (before[4] == 0xFF and before[5] & 0x38 == 0x10):
            found.append(where)
        if len(found) == MOST:
            break
    print('  ' + ' '.join(found))


for thread in sorted(process.threads(), key=lambda t: t.num):
    thread.switch()
    print(f'thread {thread.ptid[1]}')
    try:
        frame = gdb.newest_frame()
        for _ in range(40):
            if frame is None:
                break
            if frame.type() == gdb.SIGTRAMP_FRAME:
                program(int(frame.read_register('rsp')))
                break
            if (frame.name() or '').startswith('std::'):
                frame = frame.older()
                continue
            line = frame.find_sal()
            print(f'  {frame.name() or hex(frame.pc())}' + (f' {line.symtab.filename.rsplit("/", 1)[-1]}:{line.line}' if line.symtab else ''))
            frame = frame.older()
    except gdb.error as e:
        print(f'  {e}')
