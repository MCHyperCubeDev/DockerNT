#!/usr/bin/env python3
"""Stands in for the session's host, for tests of web/desktop: a picture with known pixels, sound of known pitch (left 1000 Hz,
right 3000 Hz), and what it is told, on stdout."""
import array
import fcntl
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
frame[:16] = struct.pack('<4s3I', b'PNTF', W, H, W * 4)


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


def page(by):
    """Something to scroll, all in one place, as the test knows it too: rows that differ, a photograph, and a part to see through."""
    fcntl.lockf(memory, fcntl.LOCK_EX, 1)
    for y in range(40, 440):
        n = y + by
        row = array.array('I', [(n * 2654435761 >> 8 & 0xFFFFFF) if (x // 8 + n) % 5 == 0 else 0xF0F0F0 for x in range(640)])
        if 100 <= n % 300 < 200:
            for x in range(200, 400):
                row[x] = (x + n) % 256 << 16 | (x * 3 + n) % 256 << 8 | (x + n * 5) % 256
        if 220 <= n % 300 < 240:
            for x in range(450, 500):
                row[x] = 0x80000000 | (x - 450) << 8 | n % 128 if x % 2 else 0xFF000000
        frame[HEADER + y * W * 4:HEADER + (y + 1) * W * 4] = row.tobytes()
    fcntl.lockf(memory, fcntl.LOCK_UN, 1)
    c.sendall(b'd 0 40 640 400\n')


def drag(c):
    """A window of 100 x 80 is taken at (200, 200), where it is from (150, 180) on. The picture is without it as soon as it is
    said to be apart; that is said late, so that whoever does not look at the frame's number shows neither for a moment."""
    lift = os.memfd_create('lift')
    os.ftruncate(lift, 100 * 80 * 4)
    own = mmap.mmap(lift, 0)
    own[:] = (0x00C00000).to_bytes(4, 'little') * (100 * 80)
    own[:100 * 4] = (0xFF000000).to_bytes(4, 'little') * 100  # its first row is a hole
    fcntl.lockf(memory, fcntl.LOCK_EX, 1)
    fill(150, 180, 100, 80, 0x204060)
    struct.pack_into('<I', frame, 24, 7)
    fcntl.lockf(memory, fcntl.LOCK_UN, 1)
    c.sendall(f'd 0 0 {W} {H}\n'.encode())
    time.sleep(0.3)
    c.sendmsg([b'L 7 100 80 400 0\n'], [(socket.SOL_SOCKET, socket.SCM_RIGHTS, array.array('i', [lift]))])
    c.sendall(b'M 7 150 180 1 -50 -20 0 456 0 440 640 480\nD 0 0 100 80\nd 150 180 100 80\n')


def drop(c, x, y):
    fcntl.lockf(memory, fcntl.LOCK_EX, 1)
    fill(x, y + 1, 100, 79, 0xC00000)
    struct.pack_into('<I', frame, 24, 0)
    fcntl.lockf(memory, fcntl.LOCK_UN, 1)
    c.sendall(f'M 0\nd {x} {y} 100 80\n'.encode())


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
            if line == b'k 118 0':  # F7
                fill(0, 0, W, H, 0x204060)
                fill(150, 181, 100, 79, 0xC00000)
                c.sendall(f'd 0 0 {W} {H}\n'.encode())
            if line == b'm 200 200 1':
                threading.Thread(target=drag, args=(c,), daemon=True).start()
            if line == b'm 400 300 0':  # let go
                time.sleep(0.3)
                drop(c, 350, 280)
            if line.startswith(b't page '):
                page(int(line[7:]))
            if line == b'k 120 0':  # F9
                flicker(c)
            if line == b'k 121 0':  # F10
                film(c)
