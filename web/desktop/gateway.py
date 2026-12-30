#!/usr/bin/env python3
"""Shows a session of the kernel (pocketnt --session NAME) in a browser, and sends the keyboard and the mouse back.

    web/desktop/gateway.py NAME [--port 8080] [--run pntshell.exe]

Whoever opens the page can do everything the user of the session can. So it needs the password, which is in
WEBNT_PASSWORD or made up and printed; and without a certificate it only listens on this computer: use an SSH tunnel,
or give --cert and --key. Needs nothing but Python.

What goes over the WebSocket. To the browser, text: the session's own lines (kernel/src/win32k/host.cpp), of which it
uses q, p, w, n, x and R, and "f <width> <height>" for the size of the screen. To the browser, binary: what changed, always whole:
x, y, width, height, the rows in a strip and the number of strips as 16-bit little-endian numbers, the length of each strip as 32-bit
ones, then the strips, their pixels (BGRX) deflated. From the browser: "a" for each picture it has drawn, "z <width> <height> <DPI>"
for the screen it wants, "H <pictures a second>" that this one shows, "g" when it can draw with WebGPU, and input lines (kernel/src/win32k/input.cpp).

Where there is pntpicture (web/native/pictures.cpp), pictures of the desktop are what that makes: they begin with 65535 instead of an x,
and only have what is new to the browser. "e <number>" from the browser comes back at once, with how busy the server's processor is in
percent, or -1, and how many bytes have gone to browsers. "l 1" from it asks for fewer pictures a second, where data costs
money, "l 0" for all again. "n" says that the page has lost its picture, and needs all of it.

A window that is dragged is held apart by the browser, which then only needs to be told where it is. "L <number> <width> <height>"
announces its picture, which comes like the others but with the highest bit of the number of strips set. "M", "B" and "b" are the
session's own lines with a 1 or a 0 in front: with a 1 they count from the next picture of the desktop on. So does "W", which says
where the windows are, for what the page shows before the server has done it (ahead.js).

Where a packet is lost, a connection stops until it was sent again. So that the user hardly notices, all that is small goes over a
second one too, for which "j <name>" tells the browser the address /twin/<name>: input, lines and small pictures. Who gets a message
there also gets its number among those of the first connection, which are counted from 0, and does with it what comes first.

Sound goes over WebSockets of its own, /sound/<name>, so that it does not wait behind pictures (web/desktop/voice.js). To the browser, 20 ms
at a time: which of them this is, a 32-bit little-endian number, then an Opus packet, or 960 frames of left and right as 16-bit ones.
From the browser: "opus" or "plain", "on" and "off", and "rate <kilobits a second>".

What the page's taskbar shows is JSON: bar.py.

The page /settings says and changes what is in settings.py. logins.py keeps who has logged in, for its administrator's page.

The ball lists the shared folder, and takes files from it and puts others there: files.py.

Each program can have a tab of the browser to itself instead: apps.py. "/app/..." shows one window, over a WebSocket like the desktop's.

Programs that use Direct3D are drawn by the browser's GPU, while it has one. pntgpu (driver/webgpu), a process for each such
program, connects to the abstract socket "NAME.gpu"; the browser is told "g <number>" and opens the WebSocket /gpu/<number>
for it, whose bytes go to pntgpu and back as they are. Without that socket programs draw with the processor.

For a public desktop (launch/public.py) this ends when nobody has looked for some time: --public SECONDS.
"""
import argparse
import asyncio
import base64
import collections
import contextlib
import fcntl
import gzip
import hashlib
import hmac
import http
import json
import mmap
import os
import re
import secrets
import socket
import ssl
import statistics
import struct
import sys
import time
import urllib.parse
import zlib
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import bar
import direct
import udp
from apps import Apps
from files import FOLDER, Files
from inside import inside
from logins import Logins
from settings import Settings

HERE = Path(__file__).resolve().parent
SCRIPT = 'text/javascript; charset=utf-8'
# For the page that asks for the password too. ui/ is what scripts/build_pages.sh makes of web/ui.
PUBLIC = {'/text.js': ('text.js', SCRIPT), '/apps-192.png': ('apps-192.png', 'image/png'), '/apps-512.png': ('apps-512.png', 'image/png')} | {
    f'/ui/{f.name}': (f'ui/{f.name}', SCRIPT if f.suffix == '.js' else 'text/css; charset=utf-8')
    for f in (HERE / 'ui').glob('*') if f.suffix in ('.js', '.css')}
# In the addresses of scripts and styles, another one whenever any of them changes. Some proxies (Cloudflare's, for one) let
# browsers keep these for hours, whatever we say: a script of the last version would not understand this one's pictures.
VERSION = hashlib.sha256(b''.join(f.read_bytes() for f in sorted([*HERE.glob('*.js'), *(HERE / 'ui').glob('*.[jc]s*')]))).hexdigest()[:12]


def made_from():
    """The version and the commit, which scripts/build_package.sh writes down. Nothing where this runs from the repository."""
    try:
        source = (HERE.parents[1] / 'SOURCE.txt').read_text()
    except OSError:
        return ''
    found = re.search(r'dockerNT (\S+) .*?/tree/([0-9a-f]{7})', source, re.S)
    return ' '.join(found.groups()) if found else ''


STAY = 30 * 24 * 3600     # seconds until the password is asked for again
QUIET = 0.25            # seconds without a new picture until rough ones are made better, a few at a time
SAVING = 20             # pictures a second at most for a browser that asks for fewer
EVERYBODY_GONE = 76     # what this ends with then, for launch/public.py
ACCESS_CHANGED = 77     # and when who may come in was changed: launch/entry.sh starts all again
ASKED, DEAD = 15, 60    # seconds: how often a browser is asked whether it is still there, and after how long without an answer it is not
MOST = 1 << 20          # bytes in one message from the browser: the clipboard's text is the longest
STRIPS = max(1, min(4, os.cpu_count() or 1))  # of a large picture, packed at the same time


def page(name):
    return re.sub(rb'((?:src|href)="/[^"?]+\.(?:js|css))"', rb'\1?v=' + VERSION.encode() + b'"', (HERE / name).read_bytes())


def user_of(sock):
    return struct.unpack('3i', sock.getsockopt(socket.SOL_SOCKET, socket.SO_PEERCRED, 12))[1]


def _ours():  # not os.getuid(): kernel/src/hostinfo.hpp, same_user
    a, b = socket.socketpair()
    with a, b:
        return user_of(a)


OURS = _ours()
DRAWN_AT = 4096         # where the commands are in their memory: kDrawnAt in host.cpp
LOOSE = b'\xff' * 4      # begins a message of a program that says which it is
PIECE = 1 << 18         # bytes that go on at a time between pntgpu and the browser
# What a browser may say to the session. Starting programs (r) is not among it: that is what the desktop is for.
ALLOWED = re.compile(r'(?:k \d{1,3} [01]|c \d{1,7}|m -?\d{1,5} -?\d{1,5} [0-7]|R -?\d{1,4} -?\d{1,4} [0-7]|[wh] -?\d{1,5}|z \d{1,4} \d{1,4}(?: \d{2,3})?|H \d{2,3}|f|T \d{1,2}|F \d{1,10}(?: \d \d{1,5} \d{1,5} [1-4](?: \d{1,4}){3}){1,10}|[tp] [^\r\n\0]*)')


PACKERS = ThreadPoolExecutor(STRIPS)
RESTART = 'U 9 0'       # what the taskbar says for that (web/ui/Taskbar.vue, kDo)
PICTURES = next((str(f) for f in (HERE.parents[1] / 'pntpicture', HERE.parents[1] / 'build/linux-x64/pntpicture') if os.access(f, os.X_OK)), None)
NOTHING = struct.pack('<6H3I', 65535, 0, 1, 0, 0, 0, 0, 0, 0)  # a picture without anything new, for what waits for the next one


def packed(pixels):
    pack = zlib.compressobj(1)
    return pack.compress(pixels) + pack.flush()


def rows_of(memory, offset, stride, x, y, w, h):
    at = offset + y * stride + x * 4
    if w * 4 == stride:
        return memory[at:at + h * stride]
    return b''.join([memory[row:row + w * 4] for row in range(at, at + h * stride, stride)])


def around(part, more):
    """The rectangle (left, top, right, bottom) that has both; part may be None. more is x, y, width and height."""
    x, y, w, h = more
    l, t, r, b = part or (x, y, x + w, y + h)
    return min(l, x), min(t, y), max(r, x + w), max(b, y + h)


class Pictures:
    """The process that knows what the browser shows, and packs what is new (web/native/pictures.cpp)."""

    @classmethod
    async def start(cls):
        """None when there is no such program, or it does not run here: then pictures are packed as they are."""
        if not PICTURES or os.environ.get('WEBNT_PICTURES') == '0':
            return None
        self = cls()
        self.size, self.memory = 0, None
        self.fd = os.memfd_create('pictures')
        try:
            self.process = await asyncio.create_subprocess_exec(PICTURES, str(self.fd), stdin=asyncio.subprocess.PIPE, stdout=asyncio.subprocess.PIPE, pass_fds=(self.fd,))
        except OSError:
            os.close(self.fd)
            return None
        return self

    def ask(self, *numbers):
        self.process.stdin.write(struct.pack('<9i', *numbers, *[0] * (9 - len(numbers))))

    async def answer(self):
        size, left = struct.unpack('<2I', await self.process.stdout.readexactly(8))
        return await self.process.stdout.readexactly(size), left

    async def picture(self, pixels, x, y, w, h, width, height, rough, drawn=b''):
        """The message for the browser; empty when it has all of that already. drawn: what of it programs have said they draw."""
        if len(pixels) + len(drawn) > self.size:
            if self.memory:
                self.memory.close()
            self.size = max(len(pixels) + len(drawn), width * height * 4)
            os.ftruncate(self.fd, self.size)
            self.memory = mmap.mmap(self.fd, self.size)
        self.memory[:len(pixels)] = pixels
        self.memory[len(pixels):len(pixels) + len(drawn)] = drawn
        self.ask(1, x, y, w, h, width, height, rough, len(drawn))
        data, self.anew = await self.answer()   # anew: the session has to say all characters again
        return data

    async def better(self, most):
        """Some of what was sent roughly, and whether there is more."""
        self.ask(2, most)
        return await self.answer()

    def forget(self):
        self.ask(3)

    def close(self):
        with contextlib.suppress(ProcessLookupError):
            self.process.kill()
        if self.memory:
            self.memory.close()
        os.close(self.fd)


class Processor:
    """How much of the processor time we may have is used, by all of the container."""
    FOLDER = Path('/sys/fs/cgroup')

    def __init__(self):
        self.before = self.used()
        self.percent = -1

    def used(self):
        try:
            return time.monotonic(), int(re.search(r'usage_usec (\d+)', (self.FOLDER / 'cpu.stat').read_text())[1]) / 1e6
        except (OSError, TypeError):
            return None

    def busy(self):
        now = self.used()
        if now and self.before and now[0] - self.before[0] > 1:
            try:
                most, span = (self.FOLDER / 'cpu.max').read_text().split()
                share = int(most) / int(span)
            except (OSError, ValueError):  # "max", or there is no such file: all of them
                share = len(os.sched_getaffinity(0))
            self.percent = min(100, round((now[1] - self.before[1]) / (now[0] - self.before[0]) / share * 100))
            self.before = now
        return self.percent


class Session:
    """A connection to the session's host."""

    def __init__(self, name):
        self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.sock.connect('\0' + name)
        self.sock.setblocking(False)
        self.rest = b''
        self.fds = []
        self.memory = None
        self.frame = -1
        self.sound = None       # what programs play: rate, frames in the ring, where their count is, where the ring is
        self.sound_memory = None
        self.width = self.height = self.stride = self.offset = 0
        self.drawn = None       # what programs draw, as commands: the shared memory; how many words of it have been read
        self.drawn_read = 0
        self.lift = None        # the window that is dragged: number, width, height, bytes a row, offset, memory

    async def send(self, line):
        await asyncio.get_running_loop().sock_sendall(self.sock, line.encode() + b'\n')

    async def lines(self):
        """The next lines; None when the session has ended."""
        loop = asyncio.get_running_loop()
        while True:
            try:
                data, fds, _, _ = socket.recv_fds(self.sock, 1 << 16, 8)
            except BlockingIOError:
                ready = loop.create_future()
                loop.add_reader(self.sock, lambda: ready.done() or ready.set_result(None))
                try:
                    await ready
                finally:
                    loop.remove_reader(self.sock)
                continue
            except ConnectionError:
                return None
            if not data:
                return None
            self.fds += fds         # one for each line that says so, in their order
            *whole, self.rest = (self.rest + data).split(b'\n')
            out = [line.decode('utf-8', 'replace') for line in whole]
            for line in out:
                if line.startswith('f '):
                    self.width, self.height, self.stride, self.offset = map(int, line.split()[1:5])
                    self.forget()
                    self.frame = self.fds.pop(0)  # stays open, for its lock
                    self.memory = self.mapped(self.frame)
                elif line.startswith('L '):
                    fd = self.fds.pop(0)
                    self.lift = *map(int, line.split()[1:6]), self.mapped(fd)
                    os.close(fd)
                elif line.startswith('C '):
                    fd = self.fds.pop(0)
                    self.drawn = self.mapped(fd)
                    os.close(fd)
                elif line.startswith('S '):
                    self.sound = tuple(map(int, line.split()[1:5]))
                    if self.sound_memory:
                        self.sound_memory.close()
                    fd = self.fds.pop(0)
                    self.sound_memory = self.mapped(fd)
                    os.close(fd)
            if out:
                return out

    @staticmethod
    def mapped(fd):
        return mmap.mmap(fd, os.fstat(fd).st_size, mmap.MAP_SHARED, mmap.PROT_READ)

    def played(self):
        """How many frames of sound there have ever been."""
        return struct.unpack_from('<Q', self.sound_memory, self.sound[2])[0]

    def sounds(self, first, last):
        _, size, _, ring = self.sound
        a, b = first % size, last % size
        parts = [(a, b)] if a < b else [(a, size), (0, b)]
        return b''.join(self.sound_memory[ring + x * 4:ring + y * 4] for x, y in parts)

    @contextlib.contextmanager
    def still(self):
        """While in it the host does not draw (kernel/src/win32k/host.cpp: Drawing). It waits, so only for as long as copying takes."""
        fcntl.lockf(self.frame, fcntl.LOCK_SH, 1)
        try:
            yield
        finally:
            fcntl.lockf(self.frame, fcntl.LOCK_UN, 1)

    def copy(self, x, y, w, h):
        """The pixels there, all of one moment, the number of the lift that is not in them, and the commands since the last ones. None
        if the frame has another size than we were told last."""
        with self.still():
            if struct.unpack_from('<2I', self.memory, 4) != (self.width, self.height):
                return None
            return rows_of(self.memory, self.offset, self.stride, x, y, w, h), struct.unpack_from('<I', self.memory, 24)[0], self.commands()

    def commands(self):
        """What programs have drawn since this was asked last (kernel/src/win32k/host.cpp: tell_drawn); None when that was too much."""
        if not self.drawn:
            return b''
        words = (len(self.drawn) - DRAWN_AT) // 4
        first, self.drawn_read = self.drawn_read, struct.unpack_from('<Q', self.drawn)[0]
        if self.drawn_read - first > words:
            return None
        a, b = first % words, self.drawn_read % words
        parts = [(a, b)] if a <= b else [(a, words), (0, b)]
        return b''.join(self.drawn[DRAWN_AT + x * 4:DRAWN_AT + y * 4] for x, y in parts)

    def copy_lift(self, lift, x, y, w, h):
        with self.still():
            return rows_of(lift[5], lift[4], lift[3], x, y, w, h), lift[0], b''

    async def pixels(self, x, y, w, h, lift=None):
        """A part of the picture, the number of the lift, and commands (copy)."""
        loop = asyncio.get_running_loop()
        try:
            copied = await (loop.run_in_executor(None, self.copy_lift, lift, x, y, w, h) if lift else loop.run_in_executor(None, self.copy, x, y, w, h))
        except (ValueError, TypeError, OSError):  # another frame has come meanwhile
            copied = None
        return copied or (None, 0, b'')

    async def packed(self, pixels, x, y, w, h, lift=False):
        """What goes to the browser."""
        loop = asyncio.get_running_loop()
        rows = h if w * h < 1 << 16 else -(-h // STRIPS)
        whole = memoryview(pixels)
        strips = await asyncio.gather(*(loop.run_in_executor(PACKERS, packed, whole[at:at + rows * w * 4])
                                        for at in range(0, len(pixels), rows * w * 4)))
        head = struct.pack(f'<6H{len(strips)}I', x, y, w, h, rows, len(strips) | (0x8000 if lift else 0), *map(len, strips))
        return b''.join([head, *strips])

    def forget(self):
        if self.memory:
            self.memory.close()
            os.close(self.frame)
            self.memory = None

    def close(self):
        self.sock.close()
        self.forget()
        for fd in self.fds:
            os.close(fd)
        for memory in (self.sound_memory, self.drawn):
            if memory:
                memory.close()
        self.fds, self.sound_memory, self.drawn = [], None, None


class Line:
    """How much is on the way to the browser. What waits there is old when it is seen, and what the user does is answered behind it.
    So no more is sent than the line takes in the time that it needs for the way there and back, and a little to keep it busy. Both
    are found out from when the browser says that it has a picture: the shortest time lately, and the most bytes a second.

    When pictures have to wait for that, photographs and videos become rougher, so that as many as before go through a line that
    takes less. Only when they are as rough as they may be, fewer are sent."""

    LEAST, FIRST = 1 << 14, 1 << 17   # bytes on the way: always, and as long as nothing is known
    MOST_PICTURES = 120
    WAIT = 0.04         # seconds that pictures may wait on the way, to keep the line busy
    LATELY = 10         # seconds
    FAR = 0.03          # seconds for an answer: from there on photographs come roughly first
    # Of photographs, for JPEG: 0, nothing is lost; a quality; or HALF and a quality, with half as many pixels across and down.
    HALF = 100
    ROUGHER = 0, 90, 75, 60, 45, 35, HALF + 60, HALF + 45, HALF + 30, HALF + 20
    USUAL = 2           # which of them is the best for a line that is far away
    JUDGED = 0.4        # seconds over which it is looked at how long pictures had to wait

    def __init__(self):
        self.sent = collections.deque()  # when, how many bytes, and how many had arrived, when
        self.bytes = self.last = 0
        self.there, self.when = 0, time.monotonic()   # how many bytes have arrived, and when the last did
        self.quickest = [(0.0, float('inf'))] * 2     # of this span of time and of the one before
        self.fastest = [(0.0, 0.0)] * 2               # bytes a second, the same
        self.grows = True    # nothing has waited lately: there may be room for more
        self.judged = 0.0
        self.good = time.monotonic()     # when a picture last came in time
        self.rough = 0                   # which of ROUGHER
        self.late, self.made = 0.0, time.monotonic()  # seconds that pictures came late on the average, lately; since when there is this line
        self.held = 0.0                  # seconds that pictures have waited here since `began`
        self.holds = None                # since when one does
        self.began = self.calm = time.monotonic()  # `calm`: since when none had to wait for long
        self.patience, self.tried = 2.0, 0.0       # seconds of that until it is tried whether better ones go through; when it was

    def way(self):
        return min(q for _, q in self.quickest)

    def rate(self):
        """Bytes a second; 0 while nothing is known."""
        return max(r for _, r in self.fastest)

    def far(self):
        """Whether it takes long, as far as is known."""
        return self.way() > self.FAR

    def trouble(self):
        """How bad it is: seconds that pictures come late, and as much more for each step that they had to become rougher."""
        return self.late + 0.02 * max(0, self.rough - self.USUAL)

    def quality(self):
        """Of photographs at first: one of ROUGHER."""
        return self.ROUGHER[max(self.rough, self.USUAL if self.far() else 0)]

    def hold(self):
        """There is a new picture, and the line is not ready for it."""
        if self.holds is None:
            self.holds = time.monotonic()

    def judge(self, now):
        """After a picture was sent: whether the next ones have to be rougher, or may be better."""
        if self.holds is not None:
            self.held, self.holds = self.held + now - self.holds, None
        since = now - self.began
        if since < self.JUDGED:
            return
        share, self.held, self.began = self.held / since, 0.0, now
        best = self.USUAL if self.far() else 0
        self.rough = max(self.rough, best)
        if share > 0.2:
            if now - self.tried < 3:  # better ones were too much: that is not tried again so soon
                self.patience = min(30.0, self.patience * 2)
            self.rough = min(self.rough + (1 if share < 0.5 else 2), len(self.ROUGHER) - 1)
            self.calm = now
        elif share > 0.05:
            self.calm = now
        elif self.rough > best and now - self.calm > self.patience:
            self.rough -= 1
            self.calm = self.tried = now
        elif now - self.tried > 60:
            self.patience = 2.0

    def budget(self):
        if not self.rate():
            return self.FIRST
        return max(self.LEAST, self.rate() * (self.way() * (1.5 if self.grows else 1) + self.WAIT))

    def ready(self):
        if not self.sent:
            return True
        return len(self.sent) < self.MOST_PICTURES and self.bytes + (0 if self.grows else self.last / 2) <= self.budget()

    def send(self, size):
        now = time.monotonic()
        if not self.sent:
            self.when = now
        self.sent.append((now, size, self.there, self.when))
        self.bytes += size
        self.last = size
        self.judge(now)

    def drawn(self):
        if not self.sent:
            return
        now = time.monotonic()
        then, size, there, when = self.sent.popleft()
        self.bytes -= size
        self.there += size
        self.when = now
        took = now - then
        self.quickest = self.newer(self.quickest, now, took, min)
        rate = (self.there - there) / max(now - when, 0.001)
        self.fastest = self.newer(self.fastest, now, rate, max)
        # Longer than the way and the picture itself need: something waits, or was lost.
        late = took - self.way() - size / self.rate()
        self.late += (max(0.0, late) - self.late) / 20
        if late > self.WAIT:
            self.grows = False
            # Once for all that were on the way, and not for a line that only stood still for a moment.
            if late > self.WAIT * 4 and now - self.judged > took and now - self.good > max(0.3, self.way()):
                self.fastest, self.judged = [(at, r * 0.75) for at, r in self.fastest], now
        else:
            self.good = now
            if now - self.judged > 1:
                self.grows = True

    def newer(self, spans, now, value, better):
        if now - spans[0][0] > self.LATELY / 2:
            return [(now, value), spans[0]]
        return [(spans[0][0], better(spans[0][1], value)), spans[1]]


class Paced(Line):
    """The same for the way over UDP, where pntudp finds out how much the line takes, and sends no more (web/udp/pictures.go). It says when it
    has sent a picture: so the next one only has to be there in time for that, however long the way is, and whatever is lost on it."""

    def __init__(self):
        super().__init__()
        self.waits = {}     # what it has not sent yet: by number, how many bytes

    def ready(self):
        return len(self.waits) < 2 and len(self.sent) < self.MOST_PICTURES


class WebSocket:
    """RFC 6455, as much as a browser needs."""

    def __init__(self, reader, writer):
        self.reader, self.writer = reader, writer
        self.away = [float('inf')] * 2  # seconds there and back, as pings say it: the least lately, and before
        self.heard = time.monotonic()   # when the browser last said anything
        self.took, self.asked = 0.0, None   # the same of the last one, and since when one is on its way: for files.py

    def time(self):
        """Asks how long it takes, unless that is under way."""
        if not self.asked:
            self.asked = time.monotonic()
            with contextlib.suppress(OSError, RuntimeError):
                self.put(9, struct.pack('<d', self.asked))

    async def ping(self):
        if self.writer.transport.get_write_buffer_size() == 0:
            await self.frame(9, struct.pack('<d', time.monotonic()))

    async def send(self, data):
        kind, body = (1, data.encode()) if isinstance(data, str) else (2, data)
        await self.frame(kind, body)

    async def frame(self, kind, body):
        self.put(kind, body)
        await self.writer.drain()

    def put(self, kind, body):
        n = len(body)
        head = bytes([0x80 | kind])
        head += bytes([n]) if n < 126 else struct.pack('>BH', 126, n) if n < 65536 else struct.pack('>BQ', 127, n)
        self.writer.write(head + body)

    async def receive(self, plain=False):
        """The next message as text, or as the bytes that it is; None at the end."""
        whole = b''
        while True:
            a, b = await self.reader.readexactly(2)
            self.heard = time.monotonic()
            n = b & 127
            if n == 126:
                n, = struct.unpack('>H', await self.reader.readexactly(2))
            elif n == 127:
                n, = struct.unpack('>Q', await self.reader.readexactly(8))
            if not b & 128 or n + len(whole) > MOST:
                return None
            mask = await self.reader.readexactly(4)
            body = await self.reader.readexactly(n)
            if n:
                key = (mask * (n // 4 + 1))[:n]
                body = (int.from_bytes(body, 'big') ^ int.from_bytes(key, 'big')).to_bytes(n, 'big')
            kind = a & 15
            if kind == 8:
                return None
            if kind == 9:
                await self.frame(10, body)
            elif kind == 10 and n == 8:
                sent, = struct.unpack('<d', body)
                self.away[0] = min(self.away[0], max(0.0, time.monotonic() - sent))
                if sent == self.asked:
                    self.took, self.asked = time.monotonic() - sent, None
            elif kind in (0, 1, 2):
                whole += body
                if a & 128:
                    return whole if plain else whole.decode('utf-8', 'replace')


class Twin:
    """The browser's connection for a session, and the second one that has everything small as well; and a third over UDP, if there is
    a way for it (udp.py). Sound has another one of those for itself (`voice`; its lines begin with ^ and not ~), and pictures have one (`screen`,
    %). A picture that goes that way only leaves its number here: @. If it has to come over the first after all, # and its number are
    said before it."""
    SMALL = 4096    # bytes
    LOST = 1.0      # seconds, and some times the way there and back, after which nothing has arrived over UDP any more
    AGAIN = 20      # seconds until pictures try UDP again after that, longer each time that it fails soon

    def __init__(self, web):
        self.web, self.other, self.name = web, None, secrets.token_urlsafe(12)
        self.sent = self.next = self.came = 0    # messages: sent; taken in their order; come over the first connection
        self.early = {}                          # what came before others that are still on the way, by number
        self.ready = asyncio.Event()
        self.reading = None
        self.waiting = collections.deque(maxlen=200)
        self.wake = asyncio.Event()
        self.lines = [Line(), Paced()]           # over TCP and over UDP
        self.drawing = collections.deque()       # over which of them those went that the page has not drawn
        self.under_way = {}                      # over UDP, until they have arrived: by stream and number
        self.unsent = collections.Counter()      # by stream: how many of them have not been sent
        self.goes = asyncio.Event()              # one has been
        self.said = False                        # whether the page knows that pictures come over UDP
        self.came_last = self.bad = 0.0          # when the last did; until when none go there
        self.again = self.AGAIN
        self.better = False                      # whether UDP is, where that is left to us
        self.judged = [None, None]               # of each way, when it was last left: how bad it was, when that was, for how long that counts
        self.free = lambda: None                 # called when there may be room for another picture
        self.streams = {}                        # what programs draw: by number, what sends its bytes over TCP after all
        self.watching = None
        self.udp = self.voice = self.screen = None
        if udp.Udp.possible():
            self.udp = udp.Udp(self.send, self.take_numbered)
            self.voice = udp.Udp(lambda line: self.send('^' + line[1:]), lambda text: None)
            self.screen = udp.Udp(lambda line: self.send('%' + line[1:]), lambda text: None, arrived=self.arrived, gone=self.gone)

    async def send(self, data):
        number, self.sent = self.sent, self.sent + 1
        if len(data) <= self.SMALL and (self.other or self.udp and self.udp.up):
            message = struct.pack('<IB', number & 0xFFFFFFFF, isinstance(data, str)) + (data.encode() if isinstance(data, str) else data)
            if self.udp:
                self.udp.small(message)
            if self.other:
                self.waiting.append(message)
                self.wake.set()
        await self.over_tcp(data)

    async def over_tcp(self, data):
        """What the page also gets over UDP does not wait here for a connection that stands still."""
        if len(data) > self.SMALL or not (self.udp and self.udp.up) or self.web.writer.transport.get_write_buffer_size() > 1 << 18:
            return await self.web.send(data)
        self.web.put(1 if isinstance(data, str) else 2, data.encode() if isinstance(data, str) else data)

    async def invite(self):
        """Tells the page that there may be a way over UDP."""
        if self.udp and not self.watching:
            await self.send(self.udp.invitation())
            await self.send('^' + self.voice.invitation()[1:])
            await self.send('%' + self.screen.invitation()[1:])
            self.watching = asyncio.ensure_future(self.watch())

    def over_udp(self):
        """Whether what is large goes that way now."""
        return bool(self.screen) and self.screen.up and time.monotonic() > self.bad and (self.better or self.screen.way != 'auto')

    @property
    def line(self):
        return self.lines[self.over_udp()]

    async def picture(self, data):
        line = self.line
        line.send(len(data))
        self.drawing.append(line)
        if line is self.lines[0] or len(data) <= self.SMALL:
            return await self.send(data)
        number, self.sent = self.sent, self.sent + 1
        self.large(0, number, data)
        line.waits[number] = len(data)
        self.web.put(1, b'@')

    def large(self, stream, number, data):
        if not self.under_way:
            self.came_last = time.monotonic()
        self.under_way[stream, number] = data
        self.unsent[stream] += 1
        self.screen.picture(stream, number, data)

    async def room(self, stream):
        """Waits until pntudp has sent nearly all of the stream that it was given."""
        while self.unsent[stream] > 1:
            self.goes.clear()
            await self.goes.wait()

    def forget(self, stream):
        for one in [one for one in self.under_way if one[0] == stream]:
            del self.under_way[one]
        del self.unsent[stream]

    def gone(self, stream, number):
        self.unsent[stream] = max(0, self.unsent[stream] - 1)
        self.goes.set()
        if not stream:
            self.lines[1].waits.pop(number, None)
            self.free()

    def arrived(self, stream, number):
        self.came_last = time.monotonic()
        self.under_way.pop((stream, number), None)

    def drawn(self):
        if self.drawing:
            self.drawing.popleft().drawn()

    async def after_all(self):
        """What did not arrive over UDP goes over TCP."""
        there, self.under_way = self.under_way, {}
        now = time.monotonic()
        self.again = min(300, self.again * 2) if now - self.bad < 60 and self.bad else self.AGAIN
        self.bad = now + self.again
        if self.better:  # each time it is tried, the picture stands still for a while
            last = self.judged[1]
            self.judged[1], self.better = (1.0, now, min(1800, last[2] * 3) if last else 180), False
        self.lines[1] = Paced()
        self.unsent.clear()
        self.goes.set()
        for (stream, number), data in there.items():
            if stream:
                if stream in self.streams:
                    await self.streams[stream](number, data)
                continue
            self.web.put(1, f'#{number}'.encode())
            await self.web.send(data)

    def judge(self):
        """Which way pictures take where the user leaves that to us: TCP, until they come late there and UDP takes no longer."""
        now, line = time.monotonic(), self.lines[self.better]
        if not self.screen.up or not self.screen.lately:
            self.better = False
            return
        if now - line.made < 5:
            return
        here, other = line.trouble(), self.judged[not self.better]
        if here < 0.05 or other and now - other[1] < other[2] and other[0] < here * 1.5:
            return
        if not self.better and statistics.median(self.screen.lately) > min(self.web.away) * 1.2 + 0.02:
            return
        last = self.judged[self.better]
        self.judged[self.better] = here, now, min(600, last[2] * 2) if last else 60
        self.better = not self.better
        self.lines[self.better] = Paced() if self.better else Line()

    async def watch(self):
        """How long the way over TCP is, for the sound: it takes the other one only if that is not much longer. And how pictures get
        on over UDP."""
        count = 0
        while True:
            await asyncio.sleep(0.25)
            count += 1
            if self.under_way and (not self.screen.up or time.monotonic() - self.came_last > self.LOST + 4 * statistics.median(self.screen.lately or [0.2])):
                await self.after_all()
            if self.said != self.over_udp():
                self.said = not self.said
                await self.send(f'% b {self.said:d}')
            if count % 4:
                continue
            self.judge()
            await self.web.ping()
            if count % 80 == 0:
                self.web.away = [float('inf'), self.web.away[0]]

    def take_numbered(self, text):
        number, _, text = text.partition(' ')
        if not number.isdigit() or len(number) > 15:
            return False
        self.take(int(number), text)
        return True

    def take(self, number, text):
        if number >= self.next and len(self.early) < 10000:
            self.early.setdefault(number, text)
            self.ready.set()

    async def receive(self):
        if not self.reading:
            async def read():
                while True:
                    text = await self.web.receive()
                    if text is None:
                        return
                    self.take(self.came, text)
                    self.came += 1
            self.reading = asyncio.ensure_future(read())
            self.reading.add_done_callback(lambda _: self.ready.set())
        while True:
            while self.next not in self.early:
                if self.reading.done():
                    return self.reading.result()  # None, or why it ended
                self.ready.clear()
                await self.ready.wait()
            self.next += 1
            text = self.early.pop(self.next - 1)
            if not text.startswith(('~ ', '^ ', '% ')):
                return text
            if self.udp:
                {'~': self.udp, '^': self.voice, '%': self.screen}[text[0]].heard(text)

    async def second(self, web):
        little_waits(web.writer, 2048)
        self.other = web

        async def go():
            while True:
                await self.wake.wait()
                self.wake.clear()
                while self.waiting:
                    await web.send(self.waiting.popleft())
        going = asyncio.ensure_future(go())
        try:
            while (text := await web.receive()) is not None:
                if not self.take_numbered(text):
                    return
        finally:
            if self.other is web:
                self.other = None
                self.waiting.clear()
            going.cancel()
            await asyncio.gather(going, return_exceptions=True)

    def close(self):
        for task in (self.reading, self.watching):
            if task:
                task.cancel()
        if self.udp:
            self.udp.close()
            self.voice.close()
            self.screen.close()
        if self.other:
            self.other.writer.close()


def little_waits(writer, most):
    """What waits to be sent should do so here, where something newer can take its place, and not in the system's buffers."""
    writer.transport.set_write_buffer_limits(most)  # with 0, TLS would stop for good
    for option, value in ((25, most), (13, b'bbr')):  # TCP_NOTSENT_LOWAT; TCP_CONGESTION: one that a few lost packets do not slow down
        with contextlib.suppress(OSError, AttributeError):
            writer.get_extra_info('socket').setsockopt(socket.IPPROTO_TCP, option, value)


class Sounds:
    """What the programs of a session play, for the connections that the browser has for that."""
    PLACE = 960             # frames in 20 ms
    PACKER = next((str(f) for f in (HERE.parents[1] / 'pntopus', HERE.parents[1] / 'build/linux-x64/pntopus') if os.access(f, os.X_OK)), None)
    LATELY = 25             # packets that who begins to listen gets at once: another connection may have stopped before them
    LATE = 50               # packets: older ones are left out

    class Line:
        def __init__(self, web):
            self.web, self.on, self.opus, self.rate = web, False, False, 96
            self.waiting, self.wake = collections.deque(), asyncio.Event()

        def put(self, packet):
            self.waiting.append(packet)
            while len(self.waiting) > Sounds.LATE:
                self.waiting.popleft()
            self.wake.set()

        async def run(self):
            while True:
                await self.wake.wait()
                self.wake.clear()
                while self.waiting:
                    number, plain, opus = self.waiting.popleft()
                    await self.web.send(struct.pack('<I', number) + (opus if self.opus and opus else plain))

    def __init__(self, session, heard, udp=None, away=lambda: 0):
        """heard: is told whether a page listens, and says whether it is this one that programs are heard in. away: seconds there and back over TCP."""
        self.away = away
        self.udp, self.opuses = udp, collections.deque(maxlen=3)   # the last packets: over UDP each brings those before it, too
        self.session, self.heard, self.lines, self.asked = session, heard, set(), False
        self.lately = collections.deque(maxlen=self.LATELY)

    async def listen(self, web):
        little_waits(web.writer, 2048)
        line = self.Line(web)
        self.lines.add(line)
        if not self.asked:
            self.asked = True
            await self.session.send('S')
        going = asyncio.ensure_future(line.run())
        try:
            while (text := await web.receive()) is not None:
                if text == 'opus':
                    line.opus = bool(self.PACKER)
                elif text == 'on' and not line.on:
                    line.on = True
                    for packet in self.lately:
                        line.put(packet)
                elif text == 'off':
                    line.on = False
                    line.waiting.clear()
                elif re.fullmatch(r'rate \d{1,3}', text):
                    line.rate = max(16, min(256, int(text[5:])))
        finally:
            self.lines.discard(line)
            going.cancel()
            await asyncio.gather(going, return_exceptions=True)

    def close(self):
        for line in self.lines:
            line.web.writer.close()

    async def run(self):
        packer = None
        at, silent = None, 0    # the first frame that has not been sent
        try:
            while True:
                await asyncio.sleep(0.01)
                lines = [line for line in self.lines if line.on]
                fast = bool(self.udp) and self.udp.quick(self.away()) and any(line.opus for line in self.lines)
                if not fast:
                    self.opuses.clear()  # they would come long after their time
                if not self.heard(bool(lines or fast)) or not self.session.sound_memory:
                    at = None
                    self.lately.clear()
                    continue
                now = self.session.played()
                if at is None or now < at or now - at > self.session.sound[0]:
                    at = now // self.PLACE * self.PLACE
                while now - at >= self.PLACE:
                    data = self.session.sounds(at, at + self.PLACE)
                    number, at = at // self.PLACE & 0xFFFFFFFF, at + self.PLACE
                    silent = silent + 1 if data.count(0) == len(data) else 0
                    if silent > 25:  # programs play silence for hours
                        continue
                    opus = None
                    if fast or any(line.opus for line in lines):
                        packer = packer or await asyncio.create_subprocess_exec(self.PACKER, stdin=asyncio.subprocess.PIPE, stdout=asyncio.subprocess.PIPE)
                        try:
                            packer.stdin.write(struct.pack('<i', min(line.rate for line in self.lines if line.on or line.opus) * 1000) + data)
                            size, = struct.unpack('<I', await packer.stdout.readexactly(4))
                            opus = await packer.stdout.readexactly(size)
                        except (OSError, asyncio.IncompleteReadError):  # the desktop goes on without this bit of sound
                            packer = None
                            continue
                    if fast:  # as well: only the page knows what gets there
                        self.opuses.append((number, opus))
                        rough = min(line.rate for line in self.lines) < 96
                        self.udp.sound(b''.join(struct.pack('<IH', n, len(o)) + o for n, o in list(self.opuses)[-(3 if rough else 2):]))
                    packet = number, data, opus
                    self.lately.append(packet)
                    for line in lines:
                        line.put(packet)
        finally:
            if packer:
                with contextlib.suppress(ProcessLookupError):
                    packer.kill()


class Gpus:
    """What the programs of a session draw with: the browser that looks at it."""
    count = 0                  # of all browsers: the desktop may still show pictures of programs that had the last one
    sent = 0                   # bytes to all of them, as they go: the page cannot see how small they are on the way

    def __init__(self, tell, lost):
        self.tell = tell       # a line to the browser
        self.lost = lost       # called when a program has lost what it had in the browser before
        self.waiting = {}      # by number: the program's reader and writer, until the browser has come for them
        self.open = set()      # everybody's writers
        self.server = None
        self.packs = set()     # the numbers of those that can pack what they send (RFC 7692)

    async def start(self, name, able):
        """Without a GPU (not able) there is another socket: only for programs that had one, to know that somebody is here again."""
        with contextlib.suppress(OSError):
            self.server = await asyncio.start_unix_server(self.program, '\0' + name + ('.gpu' if able else '.gpu-none'), limit=PIECE)

    async def program(self, reader, writer):
        uid = user_of(writer.get_extra_info('socket'))
        self.open.add(writer)
        taken = asyncio.get_running_loop().create_future()
        number = None
        try:
            # The kernel connects too, and leaves at once: it only looks whether anybody is here.
            if uid != OURS:
                return
            hello = await asyncio.wait_for(reader.readline(), 5)
            if hello == b'lost\n':
                return await self.lost()
            if hello not in (b'gpu\n', b'gpu deflate\n'):
                return
            number = Gpus.count = Gpus.count + 1
            self.waiting[number] = reader, writer, taken
            if b'deflate' in hello:
                self.packs.add(number)
            await self.tell(f'g {number}')
            await asyncio.wait_for(asyncio.shield(taken), 15)
            await writer.wait_closed()
        except (OSError, asyncio.TimeoutError):
            pass
        finally:
            self.waiting.pop(number, None)
            self.packs.discard(number)
            self.open.discard(writer)
            writer.close()

    async def by(self, web, number, there, writer):
        """What a program draws, to a page that has a way over UDP for it. Messages that say which they are (driver/webgpu/link.cpp) may go
        there; the page puts them in their order."""
        stream, whole = number % 65535 + 1, asyncio.Lock()

        async def after_all(_, data):
            async with whole:
                head = bytes([0x82, 126]) + struct.pack('>H', len(data)) if len(data) < 65536 else bytes([0x82, 127]) + struct.pack('>Q', len(data))
                if len(data) < 126:
                    head = bytes([0x82, len(data)])
                writer.write(head + data)
                await writer.drain()
        web.streams[stream] = after_all
        try:
            while True:
                head = await there.readexactly(2)
                n = head[1] & 127
                if n > 125:
                    more = await there.readexactly(2 if n == 126 else 8)
                    head, n = head + more, int.from_bytes(more, 'big')
                begin = await there.readexactly(min(n, 12))
                if head[0] == 0x82 and begin[:4] == LOOSE and n < 1 << 24 and web.over_udp():
                    data = begin + await there.readexactly(n - len(begin))
                    await web.room(stream)
                    web.large(stream, struct.unpack_from('<I', data, 4)[0], data)
                    continue
                async with whole:
                    Gpus.sent += len(head) + n
                    writer.write(head + begin)
                    n -= len(begin)
                    while n:
                        data = await there.read(min(n, PIECE))
                        if not data:
                            return
                        writer.write(data)
                        n -= len(data)
                        await writer.drain()
                    await writer.drain()
        except asyncio.IncompleteReadError:
            pass
        finally:
            del web.streams[stream]
            web.forget(stream)

    async def browser(self, number, reader, writer, web=None):
        there, back, taken = self.waiting.pop(number)
        taken.set_result(True)
        self.open.add(writer)

        async def pump(a, b, counted):
            while data := await a.read(PIECE):
                if counted:
                    Gpus.sent += len(data)
                b.write(data)
                await b.drain()
        tasks = [asyncio.ensure_future(pump(reader, back, False)), asyncio.ensure_future(self.by(web, number, there, writer) if web and web.screen else pump(there, writer, True))]
        try:
            await asyncio.wait(tasks, return_when=asyncio.FIRST_COMPLETED)
        finally:
            for t in tasks:
                t.cancel()
            await asyncio.gather(*tasks, return_exceptions=True)
            self.open.discard(writer)
            back.close()

    def stop(self):
        if self.server:
            self.server.close()
        for writer in self.open:
            writer.transport.abort()


INSIDE = re.compile(r'/apps|/settings|/app/(?:start/)?\w+')  # the pages of the tabs (apps.py), and that of the settings
ICON = re.compile(r'/app/icon/([0-9a-f]+)-([0-9a-f]+)-(\d+)\.png')


class Gateway:
    PAGES = {'/': ('index.html', 'text/html; charset=utf-8'), '/desktop.js': ('desktop.js', SCRIPT), '/gpu.js': ('gpu.js', SCRIPT),
             '/apps': ('apps.html', 'text/html; charset=utf-8'), '/app.js': ('app.js', SCRIPT), '/sound.js': ('sound.js', SCRIPT), '/voice.js': ('voice.js', SCRIPT),
             '/settings': ('settings.html', 'text/html; charset=utf-8'), '/ahead.js': ('ahead.js', SCRIPT), '/scroll.js': ('scroll.js', SCRIPT),
             '/pace.js': ('pace.js', SCRIPT), '/udp.js': ('udp.js', SCRIPT)}

    def __init__(self, name, password, secure, cookie=None):
        self.name, self.password, self.secure = name, password, secure
        self.cookie = cookie or secrets.token_urlsafe(32)
        self.viewer = None     # the task that serves who looks at the moment
        self.apps = Apps(self, Session, Gpus)  # or the tabs that show one program each
        self.gpus = None       # and what can be drawn with there
        self.sounds = {}       # by the name of a page's connection: what is played, for the connections that are for that
        self.twins = {}        # and the connection, for the second one
        self.zipped = {}       # our files, by name
        self.wrong = 0.0       # until when no password is tried
        self.open = False      # whether everybody may come in without one
        self.present = set()   # the connections of the pages that show the desktop, a program or the list of them
        self.left = None       # when the last of them went
        self.settings = Settings()
        self.settings.password = password
        self.logins = Logins(self.settings.file)
        self.files = Files(self)

    async def answer(self, writer, status, body=b'', kind='text/plain; charset=utf-8', more=(), cache='no-store'):
        head = [f'HTTP/1.1 {status} {http.HTTPStatus(status).phrase}', f'Content-Type: {kind}', f'Content-Length: {len(body)}',
                'Connection: close', f'Cache-Control: {cache}', 'X-Content-Type-Options: nosniff', 'X-Frame-Options: DENY',
                'Referrer-Policy: no-referrer',
                "Content-Security-Policy: default-src 'none'; script-src 'self'; style-src 'self' 'unsafe-inline'; font-src data:; img-src 'self' data:; connect-src 'self'; manifest-src 'self'; "
                "form-action 'self'; base-uri 'none'; frame-ancestors 'none'", *more]
        writer.write('\r\n'.join(head).encode() + b'\r\n\r\n' + body)
        await writer.drain()

    def pass_until(self, end):
        """The cookie of who gave the password. It ends by itself, also where somebody kept a copy."""
        return f'{end}.{hmac.new(self.cookie.encode(), str(end).encode(), "sha256").hexdigest()}'

    def known(self, headers):
        if self.open:
            return True
        for part in headers.get('cookie', '').split(';'):
            name, _, value = part.strip().partition('=')
            end = value.partition('.')[0]
            if name == 'webnt' and re.fullmatch('[0-9]{1,12}', end) and int(end) > time.time() \
                    and hmac.compare_digest(value.encode(), self.pass_until(end).encode()):
                return True
        return False

    def sign(self, id):
        return hmac.new(self.cookie.encode(), f'icon {id}'.encode(), 'sha256').hexdigest()[:32]

    async def icon(self, writer, id, size):
        body = await self.apps.icon_file(id, size)
        await self.answer(writer, 200 if body else 404, body or b'', 'image/png')

    async def script(self, writer, name, kind, query, headers):
        """A file of ours. Under the address with its version the browser may keep it: from far away the page is there much sooner."""
        body, more = (HERE / name).read_bytes(), ['Vary: Accept-Encoding']
        if len(body) > 1024 and re.search(r'\bgzip\b', headers.get('accept-encoding', '')):
            if name not in self.zipped:
                self.zipped[name] = await asyncio.get_running_loop().run_in_executor(None, gzip.compress, body, 6)
            body = self.zipped[name]
            more.append('Content-Encoding: gzip')
        await self.answer(writer, 200, body, kind, more, 'private, max-age=31536000, immutable' if query == 'v=' + VERSION else 'no-store')

    async def connected(self, reader, writer):
        try:
            head = (await asyncio.wait_for(reader.readuntil(b'\r\n\r\n'), 10)).decode('latin-1').split('\r\n')
            method, path, _ = head[0].split(' ', 2)
            headers = {k.strip().lower(): v.strip() for k, _, v in (line.partition(':') for line in head[1:] if line)}
            path, _, headers['?'] = path.partition('?')
            await self.request(reader, writer, method, path, headers)
        except (ValueError, OSError, asyncio.IncompleteReadError, asyncio.LimitOverrunError, asyncio.TimeoutError):
            pass
        finally:
            writer.close()

    def told(self):
        """What /state answers. setup.py, whose page waits for the desktop, has more to tell."""
        return {'phase': 'desktop', 'made': made_from(), 'files': bool(FOLDER)}

    async def request(self, reader, writer, method, path, headers):
        if path == '/login' and method == 'POST':
            return await self.login(reader, writer, headers)
        if path == '/logout' and method == 'POST':
            return await self.answer(writer, 303, more=['Location: /', 'Set-Cookie: webnt=; Path=/; HttpOnly; SameSite=Strict; Max-Age=0'])
        if path == '/start' and method == 'POST' and self.name and self.known(headers) and 'x-webnt' in headers:
            try:
                Session(self.name).close()
                return await self.answer(writer, 409)  # Windows runs
            except OSError:
                await self.answer(writer, 200)
                writer.close()
                os._exit(75)  # who started us starts Windows and us again (scripts/run_desktop_x64.sh)
        if path in ('/settings/state', '/settings/restart', '/settings/unlock', '/settings/logins') and method == 'POST' and self.name:
            return await self.set(reader, writer, path, headers)
        if path.startswith('/files/') and FOLDER and self.name:
            if not self.known(headers):
                return await self.answer(writer, 401)
            return await self.files.request(reader, writer, method, path, headers)
        if method != 'GET':
            return await self.answer(writer, 405)
        if path in PUBLIC:
            name, kind = PUBLIC[path]
            return await self.script(writer, name, kind, headers['?'], headers)
        if not self.known(headers):
            # A browser may ask for the icons of what is installed without the cookie: their addresses are only known with it.
            if (m := ICON.fullmatch(path)) and hmac.compare_digest(m[2], self.sign(m[1])):
                return await self.icon(writer, m[1], int(m[3]))
            # What was installed begins at a page inside. It is there again after the password (Login.vue).
            if path != '/' and not (self.name and INSIDE.fullmatch(path)):
                return await self.answer(writer, 401)
            return await self.answer(writer, 200 if path == '/' else 401, page('login.html'), self.PAGES['/'][1])
        if path == '/state':
            return await self.answer(writer, 200, json.dumps(self.told()).encode(), 'application/json')
        if path == '/settings/state' and self.name:
            return await self.answer(writer, 200, json.dumps({**self.settings.told(), 'made': made_from()}).encode(), 'application/json')
        if path == '/settings/wallpaper' and self.name:
            body = await self.wallpaper()
            return await self.answer(writer, 200 if body else 404, body, 'image/jpeg')
        if path == '/session' and self.name:
            return await self.session(reader, writer, headers)
        if path.startswith('/twin/'):
            twin = self.twins.get(path[6:])
            if not twin:
                return await self.answer(writer, 404)
            return await self.upgrade(writer, headers) and await twin.second(WebSocket(reader, writer))
        if path.startswith('/sound/'):
            sounds = self.sounds.get(path[7:])
            if not sounds:
                return await self.answer(writer, 404)
            return await self.upgrade(writer, headers) and await sounds.listen(WebSocket(reader, writer))
        if path == '/direct/session':  # it is only looked whether there is a better way: direct.py
            return await self.upgrade(writer, headers) and await direct.look(WebSocket(reader, writer), udp.Udp.the_relay())
        if path.startswith('/gpu/'):
            return await self.gpu(reader, writer, headers, path[5:])
        if self.name and (path == '/apps/session' or path.startswith('/app/') and path.endswith('/session')):
            if await self.upgrade(writer, headers):
                if path == '/apps/session':
                    with self.there(web := WebSocket(reader, writer)):
                        return await self.apps.serve(web, path)
                with self.twin(reader, writer) as web:
                    await self.apps.serve(web, path)
            return
        if self.name and re.fullmatch(r'/apps\.webmanifest|/app/\w+\.webmanifest', path):
            body = self.apps.manifest(path, self.sign)
            return await self.answer(writer, 200 if body else 404, body or b'', 'application/manifest+json')
        if self.name and (m := ICON.fullmatch(path)):
            return await self.icon(writer, m[1], int(m[3]))
        if self.name and re.fullmatch(r'/app/(start/)?\w+', path):  # the desktop's page, which looks at its address: app.js
            path = '/'
        if path == '/direct':  # was a page of its own
            return await self.answer(writer, 303, more=['Location: /settings'])
        if path not in self.PAGES:
            return await self.answer(writer, 404)
        name, kind = self.PAGES[path]
        if name.endswith('.html'):
            self.logins.note('open' if self.open else 'kept', writer, headers)
            return await self.answer(writer, 200, page(name), kind)
        await self.script(writer, name, kind, headers['?'], headers)

    async def set(self, reader, writer, path, headers):
        if not self.known(headers):
            return await self.answer(writer, 401)
        if headers.get('x-webnt') != '1':  # a page of another site cannot send it
            return await self.answer(writer, 403)
        try:
            length = int(headers.get('content-length', '0'))
            if not 0 < length <= 4096:
                raise ValueError('too long')
            asked = json.loads(await asyncio.wait_for(reader.readexactly(length), 10))
            if not isinstance(asked, dict):
                raise ValueError('no such setting')
            what = asked.get('set', {})
            if path in ('/settings/unlock', '/settings/logins') or self.settings.needs_key(what if isinstance(what, dict) else ()):
                if not await self.may_try():
                    return await self.answer(writer, 429, b'wait')
                if not self.settings.opens(asked.get('password')):
                    self.logins.note('wrong', writer, headers)
                    raise PermissionError('password')
            if path == '/settings/unlock':
                return await self.answer(writer, 200)
            if path == '/settings/logins':
                return await self.answer(writer, 200, json.dumps(self.logins.told()).encode(), 'application/json')
            if path == '/settings/restart':
                session = Session(self.name)
                try:
                    await session.send(RESTART)
                finally:
                    session.close()
                return await self.answer(writer, 202)
            again = self.settings.change(what)
        except ValueError as e:
            return await self.answer(writer, 400, str(e).encode())
        except PermissionError as e:
            if e.errno is None:  # settings.py's own; one of the system's has a number
                return await self.answer(writer, 403, str(e).encode())
            return await self.answer(writer, 500, e.strerror.encode())
        except OSError as e:
            return await self.answer(writer, 500, (e.strerror or str(e)).encode())
        await self.answer(writer, 200, json.dumps({**self.settings.told(), 'again': again}).encode(), 'application/json')
        if again and self.settings.file:
            writer.close()
            await asyncio.sleep(0.2)
            os._exit(ACCESS_CHANGED)

    def socket(self, reader, writer):
        return WebSocket(reader, writer)

    async def wallpaper(self):
        """The picture of the desktop, for the page of the settings: pntshell.exe tells every connection where it is."""
        async def look(session):
            await session.send('z 0 0')  # hears of everything, and has no screen
            await session.send('r\tpntshell.exe\twallpaper')
            while (lines := await session.lines()) is not None:
                for line in lines:
                    if line.startswith('s wallpaper '):
                        with inside(line.partition(' wallpaper ')[2]) as f:
                            return f.read()
            return b''
        try:
            session = Session(self.name)
        except OSError:
            return b''
        try:
            return await asyncio.wait_for(look(session), 10)
        except (OSError, asyncio.TimeoutError):
            return b''
        finally:
            session.close()

    async def may_try(self):
        """One try a second, whoever asks: a password cannot be guessed, and the user hardly notices."""
        now = time.monotonic()
        self.wrong, wait = max(self.wrong, now) + 1, max(0.0, self.wrong - now)
        if wait > 5:
            self.wrong -= 1
            return False
        await asyncio.sleep(wait)
        return True

    async def login(self, reader, writer, headers):
        length = int(headers.get('content-length', '0'))
        if not 0 <= length <= 4096:
            return await self.answer(writer, 413)
        form = urllib.parse.parse_qs((await asyncio.wait_for(reader.readexactly(length), 10)).decode('utf-8', 'replace'))
        to = form.get('to', [''])[0]
        if not re.fullmatch(f'(?:{INSIDE.pattern}|/)' + r'(?:\?[\w=&.%/-]*)?', to):
            to = '/'
        if not await self.may_try():
            return await self.answer(writer, 429, b'Too many tries. Wait a few seconds.')
        password = form.get('password', [''])[0]
        how = 'own' if self.settings.key() == 'own' and self.settings.opens(password) else \
            'page' if hmac.compare_digest(password.encode(), self.password.encode()) else 'wrong'
        self.logins.note(how, writer, headers)
        if how == 'wrong':
            return await self.answer(writer, 303, more=[f'Location: {to}#wrong'])
        # A proxy in front of this may be what has the certificate.
        secure = self.secure or headers.get('x-forwarded-proto', '').partition(',')[0].strip() == 'https'
        cookie = f'Set-Cookie: webnt={self.pass_until(int(time.time()) + STAY)}; Path=/; HttpOnly; SameSite=Strict; Max-Age={STAY}' + ('; Secure' if secure else '')
        await self.answer(writer, 303, more=[f'Location: {to}', cookie])

    async def upgrade(self, writer, headers, pack=False):
        """Makes a WebSocket of the connection; false when it is not to be one."""
        key = headers.get('sec-websocket-key')
        origin = urllib.parse.urlsplit(headers.get('origin', '')).netloc
        if headers.get('upgrade', '').lower() != 'websocket' or not key:
            await self.answer(writer, 400)
            return False
        # Not for another site's page, with the user's cookie. A proxy may ask for another host than the browser did, and says so
        # in a header that no page can set for a WebSocket. For one that does not say so there is WEBNT_ADDRESS.
        if origin not in (headers.get('host'), headers.get('x-forwarded-host'), os.environ.get('WEBNT_ADDRESS') or None):
            print(f'failed: a page of {origin!r} asked for the desktop of {headers.get("host")!r}. If that is the address of this page, '
                  'set DOCKERNT_ADDRESS to it.', file=sys.stderr, flush=True)
            await self.answer(writer, 403)
            return False
        accept = base64.b64encode(hashlib.sha1((key + '258EAFA5-E914-47DA-95CA-C5AB0DC85B11').encode()).digest()).decode()
        head = ['HTTP/1.1 101 Switching Protocols', 'Upgrade: websocket', 'Connection: Upgrade', f'Sec-WebSocket-Accept: {accept}']
        if pack:
            head.append('Sec-WebSocket-Extensions: permessage-deflate; client_no_context_takeover')
        writer.write('\r\n'.join([*head, '', '']).encode())
        return True

    async def gpu(self, reader, writer, headers, number):
        if not self.gpus or not number.isdigit() or int(number) not in self.gpus.waiting:
            return await self.answer(writer, 404)
        # Packing takes time, which only a real network makes up for.
        near = urllib.parse.urlsplit('//' + headers.get('host', '')).hostname in ('127.0.0.1', 'localhost', '::1')
        pack = os.environ.get('WEBNT_GPU_PACK', '0' if near else '1') != '0' and int(number) in self.gpus.packs
        if await self.upgrade(writer, headers, pack and 'permessage-deflate' in headers.get('sec-websocket-extensions', '')):
            by = urllib.parse.parse_qs(headers['?']).get('by', [''])[0]  # the page
            await self.gpus.browser(int(number), reader, writer, self.twins.get(by))

    async def session(self, reader, writer, headers):
        if not await self.upgrade(writer, headers):
            return
        with self.twin(reader, writer) as web:
            await self.desktop(web)

    @contextlib.contextmanager
    def there(self, web):
        self.present.add(web)
        try:
            yield
        finally:
            self.present.discard(web)
            self.left = time.monotonic()

    async def everybody_gone(self, seconds):
        """Returns when somebody has been here, and then nobody for this long."""
        async def ask(web):
            with contextlib.suppress(OSError, RuntimeError):
                await web.frame(9, b'')
        asked = 0.0
        while self.present or self.left is None or time.monotonic() - self.left < seconds:
            await asyncio.sleep(min(1, seconds / 10))
            now = time.monotonic()
            if now - asked >= ASKED:
                asked = now
                for web in list(self.present):
                    if now - web.heard > DEAD:  # a phone that was put away, or a network that has gone, does not say so
                        web.writer.transport.abort()
                    else:
                        asyncio.ensure_future(ask(web))

    @contextlib.contextmanager
    def twin(self, reader, writer):
        little_waits(writer, 1 << 14)
        web = Twin(WebSocket(reader, writer))
        self.twins[web.name] = web
        try:
            with self.there(web.web):
                yield web
        finally:
            del self.twins[web.name]
            web.close()

    async def desktop(self, web):
        if self.viewer:  # the desktop has one size: who comes last has it
            self.viewer.cancel()
        self.viewer = mine = asyncio.current_task()
        try:
            await self.apps.leave()  # the windows are on the desktop again
            await self.show(web)
        except asyncio.CancelledError:
            await web.send('taken')
        finally:
            if self.viewer is mine:
                self.viewer = None

    async def show(self, web, tab=None):
        """The desktop, or the window of a tab (apps.py). Returns when the window has gone."""
        try:
            session = Session(self.name)
        except OSError:
            return await web.send('x 0')
        gpus = Gpus(web.send, lambda: session.send('G'))
        dirty = None            # what changed and has not been sent
        lift_dirty = None       # the same in the picture of the window that is dragged
        lift_there = 0          # the number of the one whose picture the browser has
        lift_shown = 0          # and of the one that it shows, because the desktop's picture is without it; 0 for none
        place = holes = ''      # what M and B said last
        plan = None             # where the windows are: with the picture that shows them there
        layout = None           # where the browser's own pictures go: with the holes for them, or right before them
        packing = False
        packer = await Pictures.start()
        processor = Processor()
        def heard(listens):
            if tab:
                tab.listens = listens
            return listens and (not tab or self.apps.loud(tab))
        self.sounds[web.name] = sounds = Sounds(session, heard, web.voice, lambda: min(web.web.away))
        saving = False          # the browser pays for what it gets: fewer pictures
        wake = asyncio.Event()
        web.free = wake.set
        taskbar = None if tab else bar.Bar(self.name, session, web)

        if not tab:
            await session.send('L')
            await session.send('W')
        if packer and os.environ.get('WEBNT_COMMANDS') == '1':
            await session.send('C')
        await web.send(f'j {web.name}')
        await web.invite()

        async def from_session():
            nonlocal dirty, layout, plan, lift_dirty, place, holes
            while (lines := await session.lines()) is not None:
                for line in lines:
                    if line.startswith('f '):
                        dirty = (0, 0, session.width, session.height)
                        if packer:
                            packer.forget()  # the page empties its canvas
                        await web.send(f'f {session.width} {session.height}')
                    elif line.startswith('d '):
                        dirty = around(dirty, map(int, line.split()[1:5]))
                    elif line.startswith('D '):
                        lift_dirty = around(lift_dirty, map(int, line.split()[1:5]))
                    elif line.startswith('L '):
                        number, w, h = session.lift[:3]
                        lift_dirty, holes = (0, 0, w, h), ''
                        await web.send(f'L {number} {w} {h}')
                    elif line.startswith('B '):
                        holes = line[3:]
                        if lift_shown == session.lift[0]:
                            await web.send('B 0' + holes)
                    elif line.startswith('M ') and line != 'M 0':
                        place = line[2:]
                        if lift_shown == session.lift[0]:  # a line overtakes the pictures that are waiting: that is the point
                            await web.send('M 0 ' + place)
                    elif line.startswith('W '):
                        if line.startswith('W 1') or dirty or packing or plan:
                            plan = line
                        else:
                            await web.send(line)
                    elif line.startswith('b '):
                        if line.startswith('b 1') or dirty or packing or layout:
                            layout = line
                        else:
                            await web.send(line)
                    elif tab and line == 'e':
                        return True
                    elif tab and line == 'm':
                        await web.send('m')
                    elif line[:2] in ('R ', 'k ', 'q ', 'p ', 'w ', 'n ', 'x '):
                        await web.send(line)
                    elif taskbar:
                        await taskbar.told(line)
                if taskbar:
                    await taskbar.flush()
                wake.set()
            return False

        async def from_browser():
            nonlocal saving, dirty
            while (text := await web.receive()) is not None:
                if text == 'a':
                    web.drawn()
                    wake.set()
                elif re.fullmatch(r'e \d{1,15}', text):
                    await web.send(f'{text} {processor.busy()} {Gpus.sent}')
                elif tab and text in ('H 0', 'H 1'):
                    tab.hidden = text == 'H 0'
                    wake.set()
                elif tab and text in ('g', 'g 0'):
                    await self.apps.can_draw(tab, text == 'g')
                elif text in ('g', 'g 0') and not gpus.server:
                    self.gpus = gpus
                    await gpus.start(self.name, text == 'g' and os.environ.get('WEBNT_GPU') != '0')
                    await session.send('G')  # should a program not have noticed yet that the last one has gone
                elif text == 'n':  # the page has lost its picture, as phones take it away from pages that are not seen
                    if packer:
                        packer.forget()
                    dirty = (0, 0, session.width, session.height)
                    wake.set()
                elif text in ('l 0', 'l 1'):
                    saving = text == 'l 1'
                    wake.set()
                elif taskbar and bar.ALLOWED.fullmatch(text):
                    await session.send(text)
                elif ALLOWED.fullmatch(text):
                    if tab:
                        if text[0] in 'fktp' or text[0] in 'mR' and not text.endswith(' 0'):
                            tab.used = time.monotonic()
                        if text[0] == 'z':
                            text = f'v {tab.window}{text[1:]}'
                    await session.send(text)

        async def pictures():
            nonlocal dirty, layout, plan, packing, lift_dirty, lift_there, lift_shown
            due = 0.0
            better, quiet = False, 0.0  # something was sent only roughly; from when on it may be sent better
            between = 0.0               # when some of it was last, though other things go on: a film does not end soon
            while True:
                try:
                    await asyncio.wait_for(wake.wait(), QUIET if better else None)
                except asyncio.TimeoutError:
                    pass
                wake.clear()
                if tab and tab.hidden:  # nobody sees it: what is new then comes all at once later
                    continue
                if better and not (dirty or lift_dirty) and len(web.line.sent) < 4 and time.monotonic() >= quiet:  # nothing else is going on
                    data, better = await packer.better(16)
                    if data:
                        await web.picture(data)
                        wake.set()
                    else:
                        quiet = time.monotonic() + QUIET
                    continue
                if not (dirty or lift_dirty) or not session.memory:
                    continue
                if not web.line.ready():
                    web.line.hold()
                    continue
                if saving:  # what changes meanwhile comes with the next one
                    now = time.monotonic()
                    if now < due:
                        asyncio.get_running_loop().call_later(due - now, wake.set)
                        continue
                    due = now + 1 / SAVING
                if lift_dirty:
                    (l, t, r, b), lift_dirty, lift = lift_dirty, None, session.lift
                    pixels, number, _ = await session.pixels(l, t, r - l, b - t, lift)
                    data = pixels and await session.packed(pixels, l, t, r - l, b - t, True)
                    if data and lift is session.lift:
                        await web.picture(data)
                        lift_there = number
                    wake.set()
                    if not dirty:
                        continue
                l, t, r, b = dirty
                l, t, r, b = max(l, 0), max(t, 0), min(r, session.width), min(b, session.height)
                dirty, mine, layout, where, plan = None, layout, None, plan, None
                if l < r and t < b:
                    size = session.width, session.height
                    packing = True
                    pixels, number, drawn = await session.pixels(l, t, r - l, b - t)
                    if pixels and number and not number == lift_there == session.lift[0]:  # the picture of the window comes first
                        packing = False
                        dirty, layout, plan = around(dirty, (l, t, r - l, b - t)), layout or mine, plan or where
                        if lift_dirty:
                            wake.set()
                        continue
                    data = None
                    if pixels and size == (session.width, session.height):
                        if packer:
                            quality = web.line.quality()
                            data = await packer.picture(pixels, l, t, r - l, b - t, *size, quality, drawn or b'')
                            if drawn is None or packer.anew:
                                await session.send('C')
                            better, quiet = better or quality > 0, time.monotonic() + QUIET
                            if mine or where or number != lift_shown:
                                data = data or NOTHING
                        else:
                            data = await session.packed(pixels, l, t, r - l, b - t)
                    packing = False
                    if data == b'':
                        pass  # the browser has all of it already
                    elif data and size == (session.width, session.height):
                        if where:
                            await web.send('W 1' + where[3:])
                        if mine:
                            await web.send(mine)
                        if number != lift_shown:
                            lift_shown = number
                            if number:
                                await web.send('B 1' + holes)
                            await web.send(f'M 1 {place}' if number else 'M 1 0')
                        await web.picture(data)
                        if better and time.monotonic() - between > 0.5:
                            between = time.monotonic()
                            data, _ = await packer.better(4)
                            if data:
                                await web.picture(data)
                    else:  # it has another size now, and all of it is to be drawn
                        if packer:
                            packer.forget()
                        dirty = (0, 0, session.width, session.height)
                        layout, plan = layout or mine, plan or where
                        wake.set()
                        continue
                else:
                    layout, plan = layout or mine, plan or where
                if plan and not dirty:
                    line, plan = plan, None
                    await web.send('W 0' + line[3:])
                if layout and not dirty:
                    line, layout = layout, None
                    await web.send('b 0' + line[3:])

        tasks = [asyncio.ensure_future(f()) for f in (from_session, from_browser, pictures, sounds.run)]
        try:
            done, _ = await asyncio.wait(tasks, return_when=asyncio.FIRST_COMPLETED)
            if tasks[0] in done and not tasks[0].result():
                await web.send('x 0')
            for t in done:
                t.result()
            return tasks[0] in done and tasks[0].result()
        finally:
            for t in tasks:
                t.cancel()
            await asyncio.gather(*tasks, return_exceptions=True)
            gpus.stop()
            del self.sounds[web.name]
            sounds.close()
            if taskbar:
                taskbar.stop()
            session.close()
            if packer:
                packer.close()


def password_of():
    return os.environ.get('WEBNT_PASSWORD') or secrets.token_urlsafe(12)


async def listen(gateway, host, port, tls=None):
    server = await asyncio.start_server(gateway.connected, host, port, ssl=tls)
    print(f'http{"s" if tls else ""}://{host}:{port}/', file=sys.stderr)
    if 'WEBNT_PASSWORD' not in os.environ:
        print(f'password: {gateway.password}', file=sys.stderr, flush=True)
    return server


async def main():
    parser = argparse.ArgumentParser(description='Shows a session of the kernel in a browser.')
    parser.add_argument('session', help='the NAME of pocketnt --session NAME')
    parser.add_argument('--host', default='127.0.0.1')
    parser.add_argument('--port', type=int, default=8080)
    parser.add_argument('--cert', help='certificate chain (PEM), for HTTPS')
    parser.add_argument('--key', help='its private key')
    parser.add_argument('--container', action='store_true',
                        help='listen on every address: this is a container, whose port is published on 127.0.0.1 only')
    parser.add_argument('--run', action='append', default=[], metavar='PROGRAM', help='start this in the session first')
    parser.add_argument('--public', type=float, metavar='SECONDS', help=f'end with {EVERYBODY_GONE} when everybody has been gone for this long')
    parser.add_argument('--no-password', action='store_true', help='whoever can open the page may use the desktop')
    args = parser.parse_args()
    if args.container:
        args.host = '0.0.0.0'
    elif args.host not in ('127.0.0.1', '::1', 'localhost') and not args.cert:
        parser.error('other computers can only be served with --cert and --key')
    tls = None
    if args.cert:
        tls = ssl.create_default_context(ssl.Purpose.CLIENT_AUTH)
        tls.load_cert_chain(args.cert, args.key)
    if args.run:
        session = Session(args.session)
        for program in args.run:
            await session.send('r\t' + program)
        session.close()
    if os.environ.get('WEBNT_NOBODY'):  # Windows is only to get ready: launch/public.py ends this
        return await asyncio.Event().wait()
    # With WEBNT_COOKIE whoever is logged in stays so when this is started again.
    gateway = Gateway(args.session, password_of(), tls is not None, os.environ.get('WEBNT_COOKIE'))
    server = await listen(gateway, args.host, args.port, tls)
    gateway.open = args.no_password
    gateway.settings.public, gateway.settings.asks = args.public, not args.no_password
    if args.public:
        gateway.files.forget()
    if os.environ.get('WEBNT_AGAIN'):  # who restarted Windows may not have come back
        gateway.left = time.monotonic()
    async with server:
        if not args.public:
            await server.serve_forever()
        await gateway.everybody_gone(args.public)
        print('Everybody has gone.', file=sys.stderr, flush=True)
        os._exit(EVERYBODY_GONE)  # whatever else is still going on


if __name__ == '__main__':
    try:
        asyncio.run(main())
    except KeyboardInterrupt:
        pass
