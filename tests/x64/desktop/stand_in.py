#!/usr/bin/env python3
"""Stands in for the session's host, for tests of web/desktop: a picture with known pixels, sound of known pitch (left 1000 Hz,
right 3000 Hz), and what it is told, on stdout."""
import array
import math
import mmap
import os
import socket
import struct
import sys
import threading
import time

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


RATE, RING, COUNT_AT, RING_AT = 48000, 65536, 8, 4096
sound_memory = os.memfd_create('sound')
os.ftruncate(sound_memory, RING_AT + RING * 4)
sound = mmap.mmap(sound_memory, 0)


def play():
    period = b''.join(struct.pack('<2h', *(int(8000 * math.sin(2 * math.pi * hz * i / RATE)) for hz in (1000, 3000))) for i in range(480))
    began, at = time.monotonic(), RING - 960  # around the ring's end soon
    first = at
    while True:
        while at - first < (time.monotonic() - began) * RATE:
            for i in range(480):
                to = RING_AT + (at + i) % RING * 4
                sound[to:to + 4] = period[i * 4:i * 4 + 4]
            at += 480
            struct.pack_into('<Q', sound, COUNT_AT, at)
        time.sleep(0.005)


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
            if line == b'S':
                c.sendmsg([f'S {RATE} {RING} {COUNT_AT} {RING_AT}\n'.encode()], [(socket.SOL_SOCKET, socket.SCM_RIGHTS, array.array('i', [sound_memory]))])
                threading.Thread(target=play, daemon=True).start()
            if line == b'm 100 50 1':  # something is drawn where the mouse was pressed
                fill(90, 40, 20, 20, 0xFF8000)
                c.sendall(b'd 90 40 20 20\n')
