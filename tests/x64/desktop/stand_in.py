#!/usr/bin/env python3
"""Stands in for the session's host, for tests of web/desktop: a picture with known pixels, and what it is told, on stdout."""
import array
import fcntl
import mmap
import os
import socket
import struct
import sys
import time

W, H, HEADER = 640, 480, 4096
listener = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
listener.bind('\0' + sys.argv[1])
listener.listen(4)
memory = os.memfd_create('frame')
os.ftruncate(memory, HEADER + W * H * 4)
frame = mmap.mmap(memory, 0)
frame[:16] = struct.pack('<4s3I', b'PNTF', W, H, W * 4)


def fill(x, y, w, h, colour):
    for row in range(y, y + h):
        at = HEADER + (row * W + x) * 4
        frame[at:at + w * 4] = colour.to_bytes(4, 'little') * w


def flicker(c):
    """The whole picture, in one colour after the other. That one is there is said late, when the next is half drawn: whoever does
    not wait for the end then has two colours at a time."""
    for n in range(120):
        fcntl.lockf(memory, fcntl.LOCK_EX, 1)
        for y in range(0, H, 40):
            fill(0, y, W, 40, 0xFF0000 if n % 2 else 0x0000FF)
            time.sleep(0.001)
            if y == 200:
                c.sendall(f'd 0 0 {W} {H}\n'.encode())
        fcntl.lockf(memory, fcntl.LOCK_UN, 1)
        time.sleep(0.001)  # as long as the kernel waits at least


def film(c):
    """A small part changes 60 times a second for 8 seconds. It cannot be packed well; its first two pixels are the time in ms."""
    noise = [os.urandom(160 * 4) for _ in range(120)]
    began = time.monotonic()
    for n in range(480):
        time.sleep(max(0, began + n / 60 - time.monotonic()))
        fcntl.lockf(memory, fcntl.LOCK_EX, 1)
        for y in range(120):
            at = HEADER + (100 + y) * W * 4
            frame[at:at + 640] = noise[(y + n) % 120]
        frame[HEADER + 100 * W * 4:HEADER + 100 * W * 4 + 8] = struct.pack('<Q', int(time.monotonic() * 1000))
        fcntl.lockf(memory, fcntl.LOCK_UN, 1)
        c.sendall(b'd 0 100 160 120\n')


fill(0, 0, W, H, 0x204060)
while True:
    c, _ = listener.accept()
    rest = b''
    while data := c.recv(4096):
        *lines, rest = (rest + data).split(b'\n')
        for line in lines:
            print(line.decode(), flush=True)
            if line.startswith(b'z '):
                c.sendmsg([f'f {W} {H} {W * 4} {HEADER}\n'.encode()], [(socket.SOL_SOCKET, socket.SCM_RIGHTS, array.array('i', [memory]))])
                c.sendall(f'd 0 0 {W} {H}\nq 32513\n'.encode())
            if line == b'm 100 50 1':  # something is drawn where the mouse was pressed
                fill(90, 40, 20, 20, 0xFF8000)
                c.sendall(b'd 90 40 20 20\n')
            if line == b'k 120 0':  # F9
                flicker(c)
            if line == b'k 121 0':  # F10
                film(c)
