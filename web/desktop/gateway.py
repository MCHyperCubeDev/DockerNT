#!/usr/bin/env python3
"""Shows a session of the kernel (pocketnt --session NAME) in a browser, and sends the keyboard and the mouse back.

    web/desktop/gateway.py NAME [--port 8080] [--run pntshell.exe]

Whoever opens the page can do everything the user of the session can. So it needs the password, which is in
WEBNT_PASSWORD or made up and printed; and without a certificate it only listens on this computer: use an SSH tunnel,
or give --cert and --key. Needs nothing but Python.

What goes over the WebSocket. To the browser, text: the session's own lines (kernel/src/win32k/host.cpp), of which it
uses q, p, w, n and x, "f <width> <height>" for the size of the screen, and "s <percent>" for how large Windows draws. To
the browser, binary: what changed, always whole: x, y, width, height, the rows in a strip and the number of strips as 16-bit
little-endian numbers, the length of each strip as 32-bit ones, then the strips, their pixels (BGRX) deflated. Or four zeros,
then sound: 48000 frames a second, left and right as 16-bit little-endian numbers. From the browser: "s 1" when it can play
sound and "s 0" when not, "a" for each picture it has
drawn, "z <width> <height>" for the size it wants, and input lines (kernel/src/win32k/input.cpp).
"""
import argparse
import asyncio
import base64
import collections
import contextlib
import fcntl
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
import struct
import sys
import time
import urllib.parse
import zlib
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
SCRIPT = 'text/javascript; charset=utf-8'
# For the page that asks for the password too. ui/ is what scripts/build_pages.sh makes of web/ui.
PUBLIC = {'/text.js': ('text.js', SCRIPT)} | {
    f'/ui/{f.name}': (f'ui/{f.name}', SCRIPT if f.suffix == '.js' else 'text/css; charset=utf-8')
    for f in (HERE / 'ui').glob('*') if f.suffix in ('.js', '.css')}
STAY = 30 * 24 * 3600     # seconds until the password is asked for again
MOST = 1 << 20          # bytes in one message from the browser: the clipboard's text is the longest
STRIPS = max(1, min(4, os.cpu_count() or 1))  # of a large picture, packed at the same time
# What a browser may say to the session. Starting programs (r) is not among it: that is what the desktop is for.
ALLOWED = re.compile(r'(?:k \d{1,3} [01]|c \d{1,7}|m -?\d{1,5} -?\d{1,5} [0-7]|[wh] -?\d{1,5}|z \d{1,4} \d{1,4}|f|[tp] [^\r\n\0]*)')


PACKERS = ThreadPoolExecutor(STRIPS)


def packed(pixels):
    pack = zlib.compressobj(1)
    return pack.compress(pixels) + pack.flush()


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
        """The pixels there, all of one moment; None if the frame has another size than we were told last."""
        with self.still():
            if struct.unpack_from('<2I', self.memory, 4) != (self.width, self.height):
                return None
            at = self.offset + y * self.stride + x * 4
            if w * 4 == self.stride:
                return self.memory[at:at + h * self.stride]
            return b''.join([self.memory[row:row + w * 4] for row in range(at, at + h * self.stride, self.stride)])

    async def picture(self, x, y, w, h):
        loop = asyncio.get_running_loop()
        try:
            pixels = await loop.run_in_executor(None, self.copy, x, y, w, h)
        except (ValueError, TypeError, OSError):  # another frame has come meanwhile
            pixels = None
        if pixels is None:
            return None
        rows = h if w * h < 1 << 16 else -(-h // STRIPS)
        whole = memoryview(pixels)
        strips = await asyncio.gather(*(loop.run_in_executor(PACKERS, packed, whole[at:at + rows * w * 4])
                                        for at in range(0, len(pixels), rows * w * 4)))
        return b''.join([struct.pack(f'<6H{len(strips)}I', x, y, w, h, rows, len(strips), *map(len, strips)), *strips])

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
        if self.sound_memory:
            self.sound_memory.close()
        self.fds, self.sound_memory = [], None


class Line:
    """How much is on the way to the browser. Two pictures always may be: one is drawn while the next one comes. To someone far
    away that would be few pictures a second, so more may be as long as they do not wait for each other on the way: what waits
    there is old when it is seen. That shows in how long the answers take, compared with the shortest time lately."""

    LEAST, MOST_PICTURES = 1 << 17, 40
    WAIT = 0.04         # seconds that a picture may take longer than the quickest one
    LATELY = 10         # seconds

    def __init__(self):
        self.sent = collections.deque()  # when, and how many bytes
        self.bytes = self.last = 0
        self.budget = self.LEAST
        self.held = False    # the budget was too small for what there was
        self.cut = 0.0       # when it was last made smaller
        self.quickest = [(0.0, float('inf'))] * 2  # of this span of time and of the one before

    def ready(self):
        if len(self.sent) < 2:
            return True
        if len(self.sent) < self.MOST_PICTURES and self.bytes + self.last <= self.budget:
            return True
        self.held = True
        return False

    def send(self, size):
        self.sent.append((time.monotonic(), size))
        self.bytes += size
        self.last = size

    def drawn(self):
        if not self.sent:
            return
        now = time.monotonic()
        then, size = self.sent.popleft()
        self.bytes -= size
        took = now - then
        if now - self.quickest[0][0] > self.LATELY / 2:
            self.quickest = [(now, took), self.quickest[0]]
        elif took < self.quickest[0][1]:
            self.quickest[0] = (self.quickest[0][0], took)
        if took > min(q for _, q in self.quickest) + self.WAIT:
            if now - self.cut > took:  # once for all that were on the way
                self.budget, self.cut = max(self.LEAST, min(self.budget, self.bytes + size) * 3 // 4), now
        elif self.held:
            self.budget = min(self.budget + size, 1 << 24)
            self.held = False


class WebSocket:
    """RFC 6455, as much as a browser needs."""

    def __init__(self, reader, writer):
        self.reader, self.writer = reader, writer

    async def send(self, data):
        kind, body = (1, data.encode()) if isinstance(data, str) else (2, data)
        await self.frame(kind, body)

    async def frame(self, kind, body):
        n = len(body)
        head = bytes([0x80 | kind])
        head += bytes([n]) if n < 126 else struct.pack('>BH', 126, n) if n < 65536 else struct.pack('>BQ', 127, n)
        self.writer.write(head + body)
        await self.writer.drain()

    async def receive(self):
        """The next message as text; None at the end."""
        whole = b''
        while True:
            a, b = await self.reader.readexactly(2)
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
            elif kind in (0, 1, 2):
                whole += body
                if a & 128:
                    return whole.decode('utf-8', 'replace')


class Gateway:
    PAGES = {'/': ('index.html', 'text/html; charset=utf-8'), '/desktop.js': ('desktop.js', SCRIPT), '/sound.js': ('sound.js', SCRIPT)}

    def __init__(self, name, password, secure, cookie=None):
        self.name, self.password, self.secure = name, password, secure
        self.cookie = cookie or secrets.token_urlsafe(32)
        self.viewer = None     # the task that serves who looks at the moment
        self.wrong = 0.0       # until when no password is tried

    async def answer(self, writer, status, body=b'', kind='text/plain; charset=utf-8', more=()):
        head = [f'HTTP/1.1 {status} {http.HTTPStatus(status).phrase}', f'Content-Type: {kind}', f'Content-Length: {len(body)}',
                'Connection: close', 'Cache-Control: no-store', 'X-Content-Type-Options: nosniff', 'X-Frame-Options: DENY',
                'Referrer-Policy: no-referrer',
                "Content-Security-Policy: default-src 'none'; script-src 'self'; style-src 'self' 'unsafe-inline'; font-src data:; img-src data:; connect-src 'self'; "
                "form-action 'self'; base-uri 'none'; frame-ancestors 'none'", *more]
        writer.write('\r\n'.join(head).encode() + b'\r\n\r\n' + body)
        await writer.drain()

    def pass_until(self, end):
        """The cookie of who gave the password. It ends by itself, also where somebody kept a copy."""
        return f'{end}.{hmac.new(self.cookie.encode(), str(end).encode(), "sha256").hexdigest()}'

    def known(self, headers):
        for part in headers.get('cookie', '').split(';'):
            name, _, value = part.strip().partition('=')
            end = value.partition('.')[0]
            if name == 'webnt' and re.fullmatch('[0-9]{1,12}', end) and int(end) > time.time() \
                    and hmac.compare_digest(value.encode(), self.pass_until(end).encode()):
                return True
        return False

    async def connected(self, reader, writer):
        try:
            head = (await asyncio.wait_for(reader.readuntil(b'\r\n\r\n'), 10)).decode('latin-1').split('\r\n')
            method, path, _ = head[0].split(' ', 2)
            headers = {k.strip().lower(): v.strip() for k, _, v in (line.partition(':') for line in head[1:] if line)}
            await self.request(reader, writer, method, path.partition('?')[0], headers)
        except (ValueError, OSError, asyncio.IncompleteReadError, asyncio.LimitOverrunError, asyncio.TimeoutError):
            pass
        finally:
            writer.close()

    def told(self):
        """What /state answers. setup.py, whose page waits for the desktop, has more to tell."""
        return {'phase': 'desktop'}

    async def request(self, reader, writer, method, path, headers):
        if path == '/login' and method == 'POST':
            return await self.login(reader, writer, headers)
        if path == '/logout' and method == 'POST':
            return await self.answer(writer, 303, more=['Location: /', 'Set-Cookie: webnt=; Path=/; HttpOnly; SameSite=Strict; Max-Age=0'])
        if method != 'GET':
            return await self.answer(writer, 405)
        if path in PUBLIC:
            name, kind = PUBLIC[path]
            return await self.answer(writer, 200, (HERE / name).read_bytes(), kind)
        if not self.known(headers):
            if path != '/':
                return await self.answer(writer, 401)
            return await self.answer(writer, 200, (HERE / 'login.html').read_bytes(), self.PAGES['/'][1])
        if path == '/state':
            return await self.answer(writer, 200, json.dumps(self.told()).encode(), 'application/json')
        if path == '/session' and self.name:
            return await self.session(reader, writer, headers)
        if path not in self.PAGES:
            return await self.answer(writer, 404)
        name, kind = self.PAGES[path]
        await self.answer(writer, 200, (HERE / name).read_bytes(), kind)

    async def login(self, reader, writer, headers):
        length = int(headers.get('content-length', '0'))
        if not 0 <= length <= 4096:
            return await self.answer(writer, 413)
        form = urllib.parse.parse_qs((await asyncio.wait_for(reader.readexactly(length), 10)).decode('utf-8', 'replace'))
        # One try a second, whoever asks: the password cannot be guessed, and the user hardly notices.
        now = time.monotonic()
        self.wrong, wait = max(self.wrong, now) + 1, max(0.0, self.wrong - now)
        if wait > 5:
            self.wrong -= 1
            return await self.answer(writer, 429, b'Too many tries. Wait a few seconds.')
        await asyncio.sleep(wait)
        if not hmac.compare_digest(form.get('password', [''])[0].encode(), self.password.encode()):
            return await self.answer(writer, 303, more=['Location: /#wrong'])
        # A proxy in front of this may be what has the certificate.
        secure = self.secure or headers.get('x-forwarded-proto', '').partition(',')[0].strip() == 'https'
        cookie = f'Set-Cookie: webnt={self.pass_until(int(time.time()) + STAY)}; Path=/; HttpOnly; SameSite=Strict; Max-Age={STAY}' + ('; Secure' if secure else '')
        await self.answer(writer, 303, more=['Location: /', cookie])

    async def session(self, reader, writer, headers):
        key = headers.get('sec-websocket-key')
        origin = urllib.parse.urlsplit(headers.get('origin', '')).netloc
        if headers.get('upgrade', '').lower() != 'websocket' or not key:
            return await self.answer(writer, 400)
        # Not for another site's page, with the user's cookie. A proxy may ask for another host than the browser did, and says so
        # in a header that no page can set for a WebSocket. For one that does not say so there is WEBNT_ADDRESS.
        if origin not in (headers.get('host'), headers.get('x-forwarded-host'), os.environ.get('WEBNT_ADDRESS') or None):
            print(f'failed: a page of {origin!r} asked for the desktop of {headers.get("host")!r}. If that is the address of this page, '
                  'set WEBNT_ADDRESS to it.', file=sys.stderr, flush=True)
            return await self.answer(writer, 403)
        accept = base64.b64encode(hashlib.sha1((key + '258EAFA5-E914-47DA-95CA-C5AB0DC85B11').encode()).digest()).decode()
        writer.write(f'HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: {accept}\r\n\r\n'.encode())
        web = WebSocket(reader, writer)
        if self.viewer:  # the desktop has one size: who comes last has it
            self.viewer.cancel()
        self.viewer = mine = asyncio.current_task()
        try:
            await self.show(web)
        except asyncio.CancelledError:
            await web.send('taken')
        finally:
            if self.viewer is mine:
                self.viewer = None

    async def show(self, web):
        try:
            session = Session(self.name)
        except OSError:
            return await web.send('x 0')
        # How large Windows draws, in percent: the page shows as many of its pixels in one of the browser's.
        dpi = os.environ.get('POCKETNT_DPI', '')
        await web.send(f's {int(dpi) * 100 // 96 if dpi.isdigit() else 100}')
        dirty = None            # what changed and has not been sent
        way = Line()
        listens = False
        wake = asyncio.Event()

        async def from_session():
            nonlocal dirty
            while (lines := await session.lines()) is not None:
                for line in lines:
                    if line.startswith('f '):
                        dirty = (0, 0, session.width, session.height)
                        await web.send(f'f {session.width} {session.height}')
                    elif line.startswith('d '):
                        x, y, w, h = map(int, line.split()[1:5])
                        l, t, r, b = dirty or (x, y, x + w, y + h)
                        dirty = (min(l, x), min(t, y), max(r, x + w), max(b, y + h))
                    elif line[:2] in ('q ', 'p ', 'w ', 'n ', 'x '):
                        await web.send(line)
                wake.set()

        async def from_browser():
            nonlocal listens
            while (text := await web.receive()) is not None:
                if text == 'a':
                    way.drawn()
                    wake.set()
                elif text in ('s 0', 's 1'):
                    listens = text == 's 1'
                    if listens and not session.sound:
                        await session.send('S')
                elif ALLOWED.fullmatch(text):
                    await session.send(text)

        async def pictures():
            nonlocal dirty
            while True:
                await wake.wait()
                wake.clear()
                if not dirty or not session.memory or not way.ready():
                    continue
                l, t, r, b = dirty
                l, t, r, b = max(l, 0), max(t, 0), min(r, session.width), min(b, session.height)
                dirty = None
                if l < r and t < b:
                    size = session.width, session.height
                    data = await session.picture(l, t, r - l, b - t)
                    if data and size == (session.width, session.height):
                        way.send(len(data))
                        await web.send(data)
                    else:  # it has another size now, and all of it is to be drawn
                        dirty = (0, 0, session.width, session.height)

        async def sounds():
            at = None           # the first frame that has not been sent
            silent = 0
            while True:
                await asyncio.sleep(0.02)
                if not listens or not session.sound_memory:
                    at = None
                    continue
                rate, now = session.sound[0], session.played()
                if at is None or now - at > rate // 4:  # the connection was too slow: what is late is left out
                    at = now
                if now == at:
                    continue
                data = session.sounds(at, now)
                silent = silent + now - at if data.count(0) == len(data) else 0
                at = now
                if silent < rate // 2:  # programs play silence for hours
                    await web.send(bytes(8) + data)

        tasks = [asyncio.ensure_future(f()) for f in (from_session, from_browser, pictures, sounds)]
        try:
            done, _ = await asyncio.wait(tasks, return_when=asyncio.FIRST_COMPLETED)
            if tasks[0] in done:
                await web.send('x 0')
            for t in done:
                t.result()
        finally:
            for t in tasks:
                t.cancel()
            await asyncio.gather(*tasks, return_exceptions=True)
            session.close()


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
    # With WEBNT_COOKIE whoever is logged in stays so when this is started again.
    gateway = Gateway(args.session, password_of(), tls is not None, os.environ.get('WEBNT_COOKIE'))
    server = await listen(gateway, args.host, args.port, tls)
    async with server:
        await server.serve_forever()


if __name__ == '__main__':
    try:
        asyncio.run(main())
    except KeyboardInterrupt:
        pass
