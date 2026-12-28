#!/usr/bin/env python3
"""What a crash report that a Windows x64 program wrote (.dmp) says: the exception, and what on that thread's stack looks
like a return address.
  scripts/minidump.py FILE..."""
import struct
import sys

THREADS, MODULES, EXCEPTION = 3, 4, 6
RSP, RIP = 0x98, 0xF8  # in CONTEXT


def report(d):
    def read(form, at):
        return struct.unpack_from('<' + form, d, at)

    signature, _, count, directory = read('IIII', 0)
    if signature != 0x504D444D:
        return print('  not a minidump')
    streams = {kind: at for kind, _, at in (read('III', directory + 12 * i) for i in range(count))}
    modules = []
    for i in range(read('I', streams[MODULES])[0] if MODULES in streams else 0):
        base, size, _, _, name = read('QIIII', streams[MODULES] + 4 + 108 * i)
        length = read('I', name)[0]
        modules.append((base, size, d[name + 4:name + 4 + length].decode('utf-16-le', 'replace').rpartition('\\')[2]))

    def place(at):
        return next((f'{name}+{at - base:x}' for base, size, name in modules if base <= at < base + size), None)

    if EXCEPTION not in streams:
        return print('  no exception in it')
    thread, _, code, _, _, at, n = read('IIIIQQI', streams[EXCEPTION])
    info = read('15Q', streams[EXCEPTION] + 40)[:min(n, 15)]
    context = read('II', streams[EXCEPTION] + 160)[1]
    rsp, rip = read('Q', context + RSP)[0], read('Q', context + RIP)[0]
    print(f'  exception {code:08x} at {place(at) or hex(at)} ({", ".join(map(hex, info))}) on thread {thread}, pc {place(rip) or hex(rip)}')
    for i in range(read('I', streams[THREADS])[0] if THREADS in streams else 0):
        number, _, _, _, _, start, size, stack = read('IIIIQQII', streams[THREADS] + 4 + 48 * i)
        if number != thread:
            continue
        found = []
        for o in range(max(0, (rsp - start) & ~7), size - 7, 8):
            if where := place(read('Q', stack + o)[0]):
                found.append(where)
        print('  ' + ' '.join(found[:60]))


for file in sys.argv[1:]:
    print(file)
    try:
        with open(file, 'rb') as f:
            report(f.read())
    except (struct.error, KeyError) as e:
        print(f'  cannot be read: {e!r}')
