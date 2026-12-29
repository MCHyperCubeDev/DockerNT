#!/usr/bin/env python3
"""What pntgpu does when the browser goes: the program goes on, and has lost its GPU once somebody looks again.

    tests/x64/webgpu/away.py PNTGPU
This is the kernel, the program and the gateway to it."""
import ctypes
import mmap
import os
import socket
import struct
import subprocess
import sys
import time

LIBC = ctypes.CDLL(None)
AT = {name: i * 4 for i, name in enumerate(('head', 'tail', 'completed', 'sleeping', 'waiting', 'lost', 'ready'))} | {'left': 240}  # Header, driver/common/protocol.hpp
HEADER, RING = 4096, 16 << 20


def until(what, seconds=5):
    end = time.monotonic() + seconds
    while not (is_so := what()) and time.monotonic() < end:
        time.sleep(0.01)
    return is_so


def listener(name):
    s = socket.socket(socket.AF_UNIX)
    s.bind('\0' + name)
    s.listen()
    s.settimeout(5)
    return s


def start(program, socket_to_kernel, memory, name):
    """As the kernel does: kSocketFd and kRingFd of driver/common/protocol.hpp."""
    def place():
        a, b = (os.dup2(os.dup(fd), to) for fd, to in ((socket_to_kernel.fileno(), 100), (memory, 101)))
        os.dup2(a, 3)
        os.dup2(b, 4)
    return subprocess.Popen([program], stdin=subprocess.DEVNULL, preexec_fn=place, pass_fds=(3, 4), env={'WEBNT_GPU': name})


def run(program, viewer, reads=False, late=False):
    name = f'away{os.getpid()}{viewer}{reads}{late}'
    gateway = listener(name)
    memory = os.memfd_create('ring')
    os.ftruncate(memory, HEADER + RING)
    kernel, theirs = socket.socketpair(socket.AF_UNIX, socket.SOCK_SEQPACKET)
    gpu = start(program, theirs, memory, name)
    theirs.close()
    shared = mmap.mmap(memory, HEADER + RING)
    address = ctypes.addressof(ctypes.c_char.from_buffer(shared))

    def get(what):
        return struct.unpack_from('<I', shared, AT[what])[0]
    browser, _ = gateway.accept()
    assert browser.recv(100).startswith(b'gpu')
    hello = b'webgpu\nnumber 1'
    browser.sendall(bytes([0x82, len(hello)]) + hello)
    assert until(lambda: get('ready')) and not get('lost'), 'it did not start'
    at = 0

    def put(op, *words):
        nonlocal at
        struct.pack_into(f'<{2 + len(words)}I', shared, HEADER + at, op, 8 + 4 * len(words), *words)
        at += 8 + 4 * len(words)

    def flush(serial):
        put(1, serial, 0)
        ctypes.c_uint32.from_address(address + AT['head']).value = at  # at once: pack_into writes zeros first, and pntgpu may see them
        struct.pack_into('<I', shared, AT['sleeping'], 0)
        LIBC.syscall(202, ctypes.c_void_p(address + AT['sleeping']), 1, 1, None, None, 0)  # FUTEX_WAKE
    if reads:  # a copy from memory into a buffer that the program reads
        for number, kind in ((1, 0), (2, 1)):
            kernel.send(struct.pack('<IIQ', kind, 0, 1 << 20))
            answer, fds, _, _ = socket.recv_fds(kernel, 4, 1)
            assert struct.unpack('<I', answer)[0] == number and fds
            os.close(fds[0])
        put(6, 1, 256, 2, 0, 0, 0)
        put(25, 1, 0, 0, 0, 256, 0, 1, 0)
    flush(1)
    time.sleep(0.3)
    browser.close()
    gateway.close()
    if reads:
        time.sleep(2)
        assert get('completed') == 0, 'the program reads what has not come'
    else:
        for serial in range(2, 40):
            flush(serial)
            assert until(lambda: get('completed') == serial), f'submission {serial} is not done while nobody looks: {get("completed")}'
        time.sleep(0.5)
    assert not get('lost') and gpu.poll() is None, 'the program lost its GPU while nobody looked'
    if late:
        assert until(lambda: get('lost'), 12) and gpu.poll() is None, 'the program waits for ever'
        time.sleep(0.5)
    again = listener(name + viewer)
    said = b''
    while said != b'lost\n':  # it looks first whether somebody is there
        said = again.accept()[0].recv(100)
    assert get('lost') == 1 and until(lambda: gpu.poll() is not None), 'it goes on'
    print(f'ok      the browser has gone, and one {"without WebGPU" if viewer else "with WebGPU"} comes'
          f'{" late" if late else ""}{", while the program reads" if reads else ""}')


def begin(program):
    """The page is loaded again while the program starts: the first browser goes without a word, the next one comes later."""
    name = f'begin{os.getpid()}'
    gateway = listener(name)
    memory = os.memfd_create('ring')
    os.ftruncate(memory, HEADER + RING)
    kernel, theirs = socket.socketpair(socket.AF_UNIX, socket.SOCK_SEQPACKET)
    gpu = start(program, theirs, memory, name)
    theirs.close()
    gateway.accept()[0].close()
    gateway.close()
    time.sleep(1)
    gateway = listener(name)
    browser, _ = gateway.accept()
    hello = b'webgpu\nnumber 2'
    browser.sendall(bytes([0x82, len(hello)]) + hello)
    shared = mmap.mmap(memory, HEADER + RING)
    get = lambda what: struct.unpack_from('<I', shared, AT[what])[0]  # noqa: E731
    assert until(lambda: get('ready')) and not get('lost'), 'it does not start'
    kernel.close()
    assert until(lambda: gpu.poll() is not None), 'it outlives the program'
    print('ok      the page is loaded again while the program starts')


def closes(program, code, left):
    """The browser closes the connection while the gateway is there: the page is loaded again at once (1001), or its GPU was lost."""
    name = f'closes{os.getpid()}{code}'
    gateway = listener(name)
    memory = os.memfd_create('ring')
    os.ftruncate(memory, HEADER + RING)
    kernel, theirs = socket.socketpair(socket.AF_UNIX, socket.SOCK_SEQPACKET)
    gpu = start(program, theirs, memory, name)
    theirs.close()
    shared = mmap.mmap(memory, HEADER + RING)
    get = lambda what: struct.unpack_from('<I', shared, AT[what])[0]  # noqa: E731
    browser, _ = gateway.accept()
    hello = b'webgpu\nnumber 3'
    browser.sendall(bytes([0x82, len(hello)]) + hello)
    assert until(lambda: get('ready')) and not get('lost'), 'it did not start'
    why = struct.pack('>H', code) if code else b''
    mask = b'\x12\x34\x56\x78'
    browser.sendall(bytes([0x88, 0x80 | len(why)]) + mask + bytes(a ^ b for a, b in zip(why, mask)))
    assert until(lambda: get('lost')), 'the program does not find out'
    assert get('left') == left, f'closed with {code}, and left is {get("left")}'
    kernel.close()
    assert until(lambda: gpu.poll() is not None), 'it outlives the program'
    print(f'ok      the browser {"has gone and is back at once" if left else "has lost its GPU"}')


begin(sys.argv[1])
closes(sys.argv[1], 1001, 1)
closes(sys.argv[1], 0, 0)
for which in ('', '-none'):
    run(sys.argv[1], which)
    run(sys.argv[1], which, reads=True)
run(sys.argv[1], '', reads=True, late=True)
