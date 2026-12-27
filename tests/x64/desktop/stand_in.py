#!/usr/bin/env python3
"""Stands in for the session's host, for tests of web/desktop: a picture with known pixels, and what it is told, on stdout."""
import array
import mmap
import os
import socket
import sys

W, H, HEADER = 640, 480, 4096
listener = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
listener.bind('\0' + sys.argv[1])
listener.listen(4)
memory = os.memfd_create('frame')
os.ftruncate(memory, HEADER + W * H * 4)
frame = mmap.mmap(memory, 0)


def fill(x, y, w, h, colour):
    for row in range(y, y + h):
        at = HEADER + (row * W + x) * 4
        frame[at:at + w * 4] = colour.to_bytes(4, 'little') * w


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
