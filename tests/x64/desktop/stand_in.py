#!/usr/bin/env python3
"""Stands in for the session's host, for tests of web/desktop: a picture with known pixels, sound of known pitch (left 1000 Hz,
right 3000 Hz), and what it is told, on stdout."""
import array
import fcntl
import math
import mmap
import os
import queue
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


def film(c, photo=False):
    """A small part changes 60 times a second for 8 seconds. It cannot be packed well; without photo its first two pixels are the time in ms."""
    noise = [os.urandom(160 * 4) for _ in range(120)]
    if photo:  # nothing to see through, so that it may lose a little
        noise = [bytes(v if i % 4 < 3 else 0 for i, v in enumerate(row)) for row in noise]
    began = time.monotonic()
    for n in range(480):
        time.sleep(max(0, began + n / 60 - time.monotonic()))
        fcntl.lockf(memory, fcntl.LOCK_EX, 1)
        for y in range(120):
            at = HEADER + (100 + y) * W * 4
            frame[at:at + 640] = noise[(y + n) % 120]
        if not photo:
            frame[HEADER + 100 * W * 4:HEADER + 100 * W * 4 + 8] = struct.pack('<Q', int(time.monotonic() * 1000))
        fcntl.lockf(memory, fcntl.LOCK_UN, 1)
        c.sendall(b'd 0 100 160 120\n')


def page(by, framed=False):
    """Something to scroll, all in one place, as the test knows it too: rows that differ, a photograph, and a part to see through.
    framed: with the window's edge at the left, and a scroll bar at the right that goes the other way."""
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
        if framed:
            row[0:9] = array.array('I', [0x808080] * 9)
            row[607:640] = array.array('I', [0x404040 if by // 20 <= y < by // 20 + 60 else 0xC0C0C0] * 33)
        frame[HEADER + y * W * 4:HEADER + (y + 1) * W * 4] = row.tobytes()
    fcntl.lockf(memory, fcntl.LOCK_UN, 1)
    c.sendall(b'd 9 40 616 400\n' if framed and by != 2000 else b'd 0 40 640 400\n')  # as a browser says it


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


class Windows:
    """A red window in front of a green one, which say where they are. They do what the mouse says, but half a second late."""
    red, green = (150, 180, 250, 260), (100, 100, 400, 300)

    def __init__(self, c):
        self.c, self.order, self.taken = c, [], None
        for order in ('', 'g', 'rg'):
            self.show(order)
            time.sleep(0.1)
        self.lines = queue.Queue()
        threading.Thread(target=self.run, daemon=True).start()

    def show(self, order):
        self.order = order
        fcntl.lockf(memory, fcntl.LOCK_EX, 1)
        fill(0, 0, W, H, 0x204060)
        for w in reversed(order):
            l, t, r, b = self.red if w == 'r' else self.green
            fill(l, t, r - l, b - t, 0xC00000 if w == 'r' else 0x00C000)
        fcntl.lockf(memory, fcntl.LOCK_UN, 1)
        line = f'W 1 456 2 3 0 440 100 480 2 100 440 200 480'
        for w in order:
            l, t, r, b = self.red if w == 'r' else self.green
            line += f' {3 if w == "r" else 2} {l} {t} {r} {b} 0 0 0 1 0 0 {r - l} 20'
        self.c.sendall(f'{line}\nd 0 0 {W} {H}\n'.encode())

    def run(self):
        while line := self.lines.get():
            time.sleep(max(0, line[0] + 0.5 - time.monotonic()))
            self.mouse(*line[1:])

    def mouse(self, x, y, down):
        if down and not self.taken:
            w = next((w for w in self.order if self.at(w, x, y)), None)
            if w == 'g' and self.order == 'rg':
                self.show('gr')
            elif w is None and y >= 440 and x < 200:  # the buttons on the taskbar
                w = 'r' if x < 100 else 'g'
                self.show(self.order[1:] if self.order[:1] == w else w + self.order.replace(w, ''))
            self.taken = (w, x, y)
        elif not down and self.taken:
            w, from_x, from_y = self.taken
            self.taken = None
            if w == 'r' and (x, y) != (from_x, from_y):
                l, t, r, b = self.red
                self.red = l + x - from_x, t + y - from_y, r + x - from_x, b + y - from_y
                self.show(self.order)

    def at(self, w, x, y):
        l, t, r, b = self.red if w == 'r' else self.green
        return l <= x < r and t <= y < b


class Finger:
    """Scrolls the page with one finger, half a second late: as the kernel does it for programs that know only the wheel, by whole
    lines of 6 dots for 5.4 of the finger; or like a browser, exactly as far, but from 15 dots on, and it rolls on in its own way."""
    def __init__(self, by, own):
        self.at, self.own, self.lines, self.rolling = by, own, queue.Queue(), None
        self.down = None
        threading.Thread(target=self.run, daemon=True).start()

    def scroll(self, by):
        self.rest += by
        lines = int(self.rest) if self.own else int(self.rest / 5.4)
        self.rest -= lines if self.own else lines * 5.4
        self.at -= lines if self.own else lines * 6

    def run(self):
        shown, drawn, waiting = self.at, 0, None
        while True:
            try:
                waiting = waiting or self.lines.get(timeout=0.02 if self.rolling else None)
            except queue.Empty:
                pass
            late = waiting[0] + 0.5 - time.monotonic() if waiting else 0
            if late > 0:  # it rolls on until then
                time.sleep(min(late, 0.02) if self.rolling else late)
            if waiting and waiting[0] + 0.5 <= time.monotonic():
                self.finger(*map(int, waiting[1].split()[1:6]))
                waiting = None
            if self.rolling:
                now = time.monotonic()
                speed, began = self.rolling
                ms = (now - began) * 1000
                self.scroll(speed * ms)
                speed *= math.exp(-ms / (450 if self.own else 325))
                self.rolling = (speed, now) if abs(speed) > 0.04 else None
            if self.at != shown and (self.lines.empty() or time.monotonic() - drawn > 0.08):
                shown, drawn = self.at, time.monotonic()
                page(shown, True)

    def finger(self, at, number, x, y, state):
        if state == 1:
            self.down, self.seen, self.when, self.speed, self.rest, self.rolling, self.scrolls = y, y, at, 0, 0, None, False
        elif state == 2:
            if not self.scrolls:
                far = 15 if self.own else 10
                if abs(y - self.down) <= far:
                    return
                self.scrolls = True
                if self.own:
                    self.seen += far if y > self.down else -far
            ms = max(at - self.when, 1)
            self.scroll(y - self.seen)
            self.speed += ((y - self.seen) / ms - self.speed) * min(1, ms / 30)
            self.seen, self.when = y, at
        elif self.scrolls and at - self.when < 60 and abs(self.speed) > 0.2:
            self.rolling = (self.speed, time.monotonic())


windows = wheel = finger = None
fill(0, 0, W, H, 0x204060)
while True:
    c, _ = listener.accept()
    rest = b''
    while data := c.recv(4096):
        *lines, rest = (rest + data).split(b'\n')
        for line in lines:
            print(line.decode(), flush=True)
            if windows and line.startswith(b'm '):
                windows.lines.put((time.monotonic(), *map(int, line.split()[1:])))
                continue
            if wheel is not None and line.startswith(b'w '):  # half a second late
                wheel -= int(line[2:]) * 5 // 6
                threading.Timer(0.5, page, (wheel,)).start()
            if finger and line.startswith(b'F '):
                finger.lines.put((time.monotonic(), line))
            if line in (b't finger', b't own finger'):  # the same for a finger; the program scrolls by itself, or not
                finger = Finger(2000, line != b't finger')
                c.sendall(b'W 0 456 0 %d 0 0 640 480 0 %d 0 0\n' % ((7, 8) if finger.own else (6, 0)))
                page(2000, True)
            if line.startswith(b't hold '):  # a program takes the mouse for itself, or lets it go
                c.sendall(b'R %s\n' % line[7:])
            if line == b't wheel':  # a window over all of it, whose page can be scrolled
                wheel = 2000
                c.sendall(b'W 0 456 0 5 0 0 640 480 0 0 0 0\n')
                page(wheel)
            if line == b't windows':
                windows = Windows(c)
            if line == b't no windows':
                windows = None
                c.sendall(b'W 0 456 0\n')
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
            if line.startswith(b't during '):  # a page, and while that is packed the desktop begins anew, as when its size changes
                late, by = map(int, line.split()[2:])
                page(by)
                time.sleep(late / 1000)
                c.sendmsg([f'f {W} {H} {W * 4} {HEADER}\n'.encode()], [(socket.SOL_SOCKET, socket.SCM_RIGHTS, array.array('i', [memory]))])
                c.sendall(f'd 0 0 {W} {H}\n'.encode())
            if line in (b'k 119 1', b'k 119 0'):  # F8: a corner shows whether it is down
                fcntl.lockf(memory, fcntl.LOCK_EX, 1)
                fill(600, 440, 40, 40, 0xFFFF00 if line.endswith(b'1') else 0x00FFFF)
                fcntl.lockf(memory, fcntl.LOCK_UN, 1)
                c.sendall(b'd 600 440 40 40\n')
            if line == b'k 122 0':  # F11: the film, without end and while other things are done
                threading.Thread(target=lambda: [film(c, True) for _ in range(1000)], daemon=True).start()
            if line == b'k 120 0':  # F9
                flicker(c)
            if line == b'k 121 0':  # F10
                film(c)
