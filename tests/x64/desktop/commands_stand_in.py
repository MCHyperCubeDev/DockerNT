#!/usr/bin/env python3
"""Stands in for the session's host, for commands.mjs: it draws at random and says so, or says something else, or nothing.
On stdin: "right", "wrong", "text", "scroll", "sideways", "flood", or "size W H"; the answer on stdout is "done", when all has been said."""
import array
import fcntl
import mmap
import os
import random
import socket
import struct
import sys
import threading

HEADER, AT, RING = 4096, 4096, 1 << 14  # a small ring, so that its end comes often
FILL, TEXT, COPY, GLYPH = 1, 2, 3, 4
draw = random.Random(int(sys.argv[2]))
W, H = 640, 480
memory = os.memfd_create('frame')
os.ftruncate(memory, HEADER + 1000 * 800 * 4)
frame = mmap.mmap(memory, 0)
shown = memoryview(frame)[HEADER:].cast('I')
ring_memory = os.memfd_create('drawn')
os.ftruncate(ring_memory, AT + RING * 4)
ring = mmap.mmap(ring_memory, 0)
words = memoryview(ring)[AT:].cast('I')
written, told, client = 0, set(), None

letters = []
for _ in range(300):
    w, h = draw.randint(1, 14), draw.randint(1, 16)
    letters.append((w, h, draw.randint(-3, 3), draw.randint(1, 14), bytes(draw.choice((0, 0, 255, 252, draw.randrange(256))) for _ in range(w * h))))


def say(*c):
    global written
    for one in c:
        words[written % RING] = one & 0xFFFFFFFF
        written += 1


def say_letters(numbers):
    for n in set(numbers) - told:
        w, h, left, top, alpha = letters[n]
        alpha += bytes(-len(alpha) % 4)
        say(9 + len(alpha) // 4, GLYPH, n, w | h << 16, left, top, 0, 0, 0, *struct.unpack(f'<{len(alpha) // 4}I', alpha))
        told.add(n)


def fill(l, t, r, b, colour):
    row = array.array('I', [colour]) * (r - l)
    for y in range(t, b):
        shown[y * W + l:y * W + r] = row


def ink(colour, under, a):
    if a >= 250:
        return colour
    return sum(((colour >> s & 255) * a + (under >> s & 255) * (255 - a)) // 255 << s for s in (0, 8, 16))


def text(box, colour, places):
    for n, x, baseline in places:
        w, h, left, top, alpha = letters[n]
        for i, a in enumerate(alpha):
            px, py = x + left + i % w, baseline - top + i // w
            if a and box[0] <= px < box[2] and box[1] <= py < box[3]:
                shown[py * W + px] = ink(colour, shown[py * W + px], a)


def copy(l, t, r, b, dx, dy):
    rows = [shown[(y - dy) * W + l - dx:(y - dy) * W + r - dx].tolist() for y in range(t, b)]
    for y, row in zip(range(t, b), rows):
        shown[y * W + l:y * W + r] = array.array('I', row)


def box(least=1):
    l, t = draw.randrange(W - least), draw.randrange(H - least)
    return l, t, draw.randint(l + least, W), draw.randint(t + least, H)


def line(colour, l=None, t=None, n=None):
    """Characters beside each other, cut off somewhere."""
    x, baseline, places = draw.randint(-10, W) if l is None else l, draw.randint(0, H) if t is None else t, []
    for _ in range(n or draw.randint(1, 60)):
        places.append((draw.randrange(len(letters)), x, baseline))
        x += draw.randint(2, 14)
    where = max(0, places[0][1] - 5), max(0, baseline - 20), min(W, x + 20), min(H, baseline + 20)
    if where[0] >= where[2] or where[1] >= where[3]:
        return
    text(where, colour, places)
    return where, places


def step(what):
    def tell_text(drawn, colour):
        if drawn:
            say_letters([p[0] for p in drawn[1]])
            say(9 + 3 * len(drawn[1]), TEXT, 1, *drawn[0], colour, len(drawn[1]), *(v for p in drawn[1] for v in p))

    colours = [draw.randrange(1 << 24) for _ in range(4)] + [0, 0xFFFFFF]
    if what == 'text':  # a page of it
        fill(0, 0, W, H, 0xFFFFFF)
        say(9, FILL, 1, 0, 0, W, H, 0xFFFFFF, 0)
        for y in range(20, H, 20):
            tell_text(line(0x202020, 10, y, 40), 0x202020)
    elif what in ('scroll', 'sideways'):
        dx, dy = (0, draw.choice((-60, 40))) if what == 'scroll' else (draw.choice((-48, 30)), 0)
        l, t, r, b = max(0, dx) + 20, max(0, dy) + 20, W + min(0, dx) - 20, H + min(0, dy) - 20
        copy(l, t, r, b, dx, dy)
        say(9, COPY, 1, l, t, r, b, dx, dy)
    elif what == 'flood':  # more than there is room for
        for _ in range(RING // 9 + 50):
            say(9, FILL, 1, 0, 0, 8, 8, draw.randrange(1 << 24), 0)
        fill(0, 0, 300, 300, colours[0])
        told.clear()
    else:
        for _ in range(draw.randint(1, 12)):
            lie = what == 'wrong' and draw.randrange(6)  # 1: nothing is said; 2: only said; 3: another colour; 4: another place; 5: no sense at all
            before = shown[:W * H].tolist() if lie == 2 else None
            colour, off = draw.choice(colours), 5 if lie == 4 else 0
            said = colour ^ 0x010101 if lie == 3 else colour
            kind = draw.randrange(4)
            if kind == 0:
                l, t, r, b = box()
                fill(l, t, r, b, colour)
                lie == 1 or say(9, FILL, 1, l + off, t, r + off, b, said, 0)
            elif kind == 1:
                dx, dy = draw.randint(-90, 90), draw.randint(-90, 90)
                l, t, r, b = box(100)
                l, t, r, b = max(l, dx), max(t, dy), min(r, W + dx), min(b, H + dy)
                if l < r and t < b:
                    copy(l, t, r, b, dx, dy)
                    lie == 1 or say(9, COPY, 1, l, t, r, b, dx + off, dy)
            else:
                drawn = line(colour)
                if drawn and lie != 1:
                    tell_text((drawn[0], [(n, x + off, y) for n, x, y in drawn[1]]), said)
            if before:
                shown[:W * H] = array.array('I', before)
            if lie == 5:
                say(*draw.choice(((9, TEXT, 1, 0, 0, 50, 50, 1, 7), (12, TEXT, 1, 0, 0, 90, 90, 1, 1, 99999, 5, 5), (9, COPY, 1, 0, 0, W, H, 1 << 31, 1 << 31), (9, FILL, 1, 1 << 31, 5, 1, 9, 0, 0),
                                  (9, 77, 1, 0, 0, 5, 5, 0, 0), (10, GLYPH, 3000, 64 | 64 << 16, 0, 0, 0, 0, 0, 1), (9, FILL, 1, -50, -50, 9999, 9999, 0x123456, 0))))


def send(line, *fds):
    client.sendmsg([line.encode() + b'\n'], [(socket.SOL_SOCKET, socket.SCM_RIGHTS, array.array('i', fds))] if fds else [])


def begin():
    frame[:16] = struct.pack('<4s3I', b'PNTF', W, H, W * 4)
    send(f'f {W} {H} {W * 4} {HEADER}', memory)
    send(f'd 0 0 {W} {H}')


def orders():
    global W, H
    for order in sys.stdin:
        fcntl.lockf(memory, fcntl.LOCK_EX, 1)
        if order.startswith('size'):
            W, H = map(int, order.split()[1:])
            fill(0, 0, W, H, 0x204060)
            begin()
        else:
            step(order.strip())
            struct.pack_into('<Q', ring, 0, written)
            send(f'd 0 0 {W} {H}')
        fcntl.lockf(memory, fcntl.LOCK_UN, 1)
        print(f'done {memory}', flush=True)


listener = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
listener.bind('\0' + sys.argv[1])
listener.listen(4)
fill(0, 0, W, H, 0x204060)
threading.Thread(target=orders, daemon=True).start()
while True:
    client, _ = listener.accept()
    rest, rang = b'', False
    while data := client.recv(4096):
        *lines, rest = (rest + data).split(b'\n')
        for one in lines:
            if one.startswith(b'z '):
                begin()
            if one == b'C':  # once more: all characters are said again
                told.clear()
                if not rang:
                    rang = True
                    send(f'C {RING * 4}', ring_memory)
                print('asked', flush=True)
