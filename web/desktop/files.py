"""The shared folder: Downloads of the user in Windows, which the ball over the desktop lists (web/ui/Files.vue). A part of gateway.py.

  GET  /files/list?path=A/B                 what is in it, as JSON: {"items": [{"name", "folder", "size", "time"}], "more", "free"}
  GET  /files/get?path=A/B.zip              the file; also a part of it (Range), so that browsers go on where a download was cut off
  WebSocket /files/put?path=A&name=B.zip&size=N&id=ID     a file that comes. "at N": so many bytes are there already, said at first and after each message;
                                            the browser sends what follows. "name B.zip": it is complete, and has this name: where there is
                                            one already it gets a number. "no 507": it is not taken, with the reason as HTTP has it.
  WebSocket /files/udp?path=A/B.zip                       the file by WebRTC. A connection of its own, since what is under way would hold up keys and sound:
                                            "size N", then what udp.py and udp.js say to each other

WEBNT_FILES is the folder; scripts/run_desktop_x64.sh says so. What is not complete yet is beside Windows, in uploads/. No link is followed:
programs could make one that leads out of Windows.
"""
import asyncio
import contextlib
import json
import os
import re
import shutil
import socket
import stat
import struct
import time
import urllib.parse
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import inside
import udp

FOLDER = os.environ.get('WEBNT_FILES', '')
MOST = 5000                 # names in one list
SPARE = 256 << 20           # bytes that stay free: Windows needs some, too
FORGOTTEN = 3600            # seconds after which what never became complete is deleted
AT_ONCE = 4                 # files that go by UDP: each takes a process
HIDDEN = {'desktop.ini', 'thumbs.db'}
RESERVED = re.compile(r'(?:con|prn|aux|nul|com[0-9¹²³]|lpt[0-9¹²³])(?:\..*)?', re.I)
DISK = ThreadPoolExecutor(2)


def on_disk(what, *args):
    return asyncio.get_running_loop().run_in_executor(DISK, what, *args)


class Refused(Exception):
    """With the status for the browser."""


def why(error):
    if isinstance(error, Refused):
        return error.args[0]
    if isinstance(error, ValueError):   # also a name that is no text
        return 400
    return {28: 507, 122: 507, 2: 404, 20: 404, 36: 404, 40: 404}.get(error.errno, 500)   # ENOSPC, EDQUOT; ENOENT, ENOTDIR, ENAMETOOLONG, ELOOP


def parts(path):
    found = [p for p in path.split('/') if p]
    if any(p in ('.', '..') or '\0' in p for p in found):
        raise Refused(400)
    return found


def opened(path, folder=False):
    """A descriptor for what is there, below the shared folder."""
    names = parts(path)
    if not folder and not names:
        raise Refused(400)
    at = os.open(FOLDER, os.O_RDONLY | os.O_DIRECTORY | os.O_NOFOLLOW | os.O_CLOEXEC)
    try:
        inside.check(at)
    except BaseException:
        os.close(at)
        raise
    for i, name in enumerate(names):
        kind = os.O_DIRECTORY if folder or i < len(names) - 1 else os.O_NONBLOCK
        try:
            there = os.open(name, os.O_RDONLY | os.O_NOFOLLOW | os.O_CLOEXEC | kind, dir_fd=at)
        finally:
            os.close(at)
        at = there
    if not folder and not stat.S_ISREG(os.fstat(at).st_mode):
        os.close(at)
        raise Refused(404)
    return at


def listed(path):
    at = opened(path, True)
    try:
        items = []
        with os.scandir(at) as entries:
            for e in entries:
                if e.name.lower() in HIDDEN or e.is_symlink():
                    continue
                with contextlib.suppress(OSError, UnicodeEncodeError):
                    e.name.encode()
                    s = e.stat(follow_symlinks=False)
                    if stat.S_ISDIR(s.st_mode) or stat.S_ISREG(s.st_mode):
                        items.append({'name': e.name, 'folder': stat.S_ISDIR(s.st_mode), 'size': s.st_size, 'time': int(s.st_mtime)})
        items.sort(key=lambda i: (not i['folder'], -i['time'], i['name']))
        return {'items': items[:MOST], 'more': len(items) > MOST, 'free': room(at)}
    finally:
        os.close(at)


def room(at):
    s = os.statvfs(at)
    return max(0, s.f_bavail * s.f_frsize - SPARE)


def allowed(name):
    """The name as Windows takes it."""
    name = re.sub(r'[<>:"/\\|?*\x00-\x1f]', '_', name).rstrip(' .')
    base, ext = os.path.splitext(name)
    while len(name.encode()) > 240 or len(name.encode('utf-16-le')) > 480:  # room for a number
        base, ext = (base[:-1], ext) if base else ('', ext[:-1])
        name = base + ext
    return f'_{name}' if not name or RESERVED.fullmatch(name) else name


def put_there(source, path, name):
    """Moves a complete file into the folder. Returns the name that it got."""
    at = opened(path, True)
    try:
        taken = {n.lower() for n in os.listdir(at)}
        base, ext = os.path.splitext(name)
        free, number = name, 0
        while free.lower() in taken:
            number += 1
            free = f'{base} ({number}){ext}'
        os.rename(source, free, dst_dir_fd=at)
        return free
    finally:
        os.close(at)


class Pace:
    """How fast files may go to browsers, all together, while somebody looks at the desktop. They would fill the line, and what the user does would be
    answered behind them. So the way there and back is timed all the while: when it gets longer they are slowed down until it is short again. What comes from a browser is held back there (web/ui/files.js), before the line."""
    FIRST, LEAST = 1 << 20, 1 << 16     # bytes a second
    EVERY = 0.25                        # seconds
    LONGER = 0.08                       # seconds that the way may take longer

    def __init__(self, pages):
        """pages: gives the connections of those who look (gateway.py, WebSocket)."""
        self.pages, self.users, self.running = pages, 0, None
        self.rate, self.free, self.went = self.FIRST, 0.0, 0
        self.top, self.slowed = float('inf'), False     # what was too much lately; whether it still is
        self.others = set()     # are told the rate: what goes by UDP keeps to it by itself

    @contextlib.contextmanager
    def busy(self, told=None):
        self.users += 1
        if told:
            self.others.add(told)
            told(self.rate)
        if not self.running or self.running.done():
            self.running = asyncio.ensure_future(self.run())
        try:
            yield
        finally:
            self.users -= 1
            self.others.discard(told)

    def piece(self):
        """How many bytes to take at a time."""
        return int(max(1 << 14, min(1 << 18, self.rate / 20))) & ~4095

    async def take(self, size):
        self.went += size
        now = time.monotonic()
        self.free = max(self.free, now) + size / self.rate
        if self.free > now:
            await asyncio.sleep(self.free - now)

    async def run(self):
        """Ends some time after the last file: the next one then begins with what this one found out."""
        usual, held, idle = {}, 0.0, 0
        while idle < 40:
            idle = 0 if self.users else idle + 1
            asked = time.monotonic()
            pages = [p for p in self.pages() if asked - p.heard < 5]    # not a phone that was put away
            for p in pages:
                p.time()
            await asyncio.sleep(self.EVERY)
            now, longer = time.monotonic(), 0.0
            for p in pages:
                took = max(p.took, now - p.asked if p.asked else 0.0)   # also one that is not back yet
                usual[p] = min(took, usual.get(p, float('inf')) + 0.0005, p.away[0], p.away[1])
                longer = max(longer, took - usual[p])
            went, self.went = self.went / (now - asked), 0
            if not self.users:
                continue
            if longer > self.LONGER + max(usual.values(), default=0) / 4:
                if not self.slowed:
                    self.top, self.slowed = min(self.rate, went) if went > self.rate / 3 else self.rate, True
                    self.rate = self.top / 2
                elif now > held:
                    self.rate = max(self.LEAST, self.rate / 2)
                else:
                    continue
                held = now + 4 * self.EVERY + max(usual.values())   # what is changed is only seen after a while
            elif self.slowed:       # what waited has gone
                self.rate, self.slowed = max(self.LEAST, self.top * 0.75), False
                held = now + self.EVERY + max(usual.values())
            elif self.users and now > held and (went > self.rate / 2 or self.others or not pages):
                self.rate = min(1e9, self.rate * (4 if not pages else 1.3 if self.rate < self.top * 0.7 else 1.04))
                self.top *= 1.01
            for told in list(self.others):
                told(self.rate)


class Files:
    def __init__(self, gateway):
        self.gateway = gateway
        self.pace = Pace(lambda: gateway.present)
        self.uploads = Path(FOLDER).parents[2].parent / 'uploads' if FOLDER else None    # beside rootfs, so that it only has to be renamed
        self.done = {}          # by number, the names of what is complete: should the answer have been lost
        self.coming = {}        # by number, the connections that bring some right now
        self.sending = 0

    def forget(self):
        """Nothing of the last visitor stays (launch/public.py)."""
        if self.uploads:
            shutil.rmtree(self.uploads, ignore_errors=True)

    async def request(self, reader, writer, method, path, headers):
        asked = {k: v[0] for k, v in urllib.parse.parse_qs(headers['?'], keep_blank_values=True).items()}
        answer = self.gateway.answer
        try:
            if method == 'GET' and path == '/files/list':
                return await answer(writer, 200, json.dumps(await on_disk(listed, asked.get('path', ''))).encode(), 'application/json')
            if method == 'GET' and path == '/files/get':
                return await self.get(writer, asked.get('path', ''), headers)
            if method == 'GET' and path == '/files/udp':
                return await self.by_udp(reader, writer, asked.get('path', ''), headers)
            if method == 'GET' and path == '/files/put':
                if await self.gateway.upgrade(writer, headers):
                    await self.taken(self.gateway.socket(reader, writer), asked)
                return
            status = 404
        except (ConnectionError, asyncio.IncompleteReadError):
            raise
        except (OSError, ValueError, Refused) as e:
            status = why(e)
        await answer(writer, status)

    # ---- to the browser ----
    async def get(self, writer, path, headers):
        file = await on_disk(opened, path)
        try:
            about = os.fstat(file)
            size, tag = about.st_size, f'"{about.st_ino:x}-{about.st_size:x}-{about.st_mtime_ns:x}"'
            first, end, status, more = 0, size, 200, []
            wanted = re.fullmatch(r'bytes=(\d{0,18})-(\d{0,18})', headers.get('range', ''))
            if wanted and any(wanted.groups()) and headers.get('if-range', tag) == tag:
                a, b = wanted.groups()
                first, end = (int(a), min(size, int(b) + 1) if b else size) if a else (max(0, size - int(b)), size)
                if first >= end:
                    return await self.gateway.answer(writer, 416, more=[f'Content-Range: bytes */{size}'])
                status, more = 206, [f'Content-Range: bytes {first}-{end - 1}/{size}']
            name = urllib.parse.quote(parts(path)[-1], safe='')
            writer.write('\r\n'.join([f'HTTP/1.1 {status} {"OK" if status == 200 else "Partial Content"}', 'Content-Type: application/octet-stream',
                                      f'Content-Length: {end - first}', f"Content-Disposition: attachment; filename*=UTF-8''{name}", 'Accept-Ranges: bytes', f'ETag: {tag}',
                                      'Connection: close', 'Cache-Control: private, no-cache', 'X-Accel-Buffering: no', 'X-Content-Type-Options: nosniff', 'Referrer-Policy: no-referrer', *more, '', '']).encode())
            writer.transport.set_write_buffer_limits(1 << 17)
            with contextlib.suppress(OSError, AttributeError):  # as gateway.py's little_waits: little of it is in the system's buffers, where nothing can hold it back
                writer.get_extra_info('socket').setsockopt(socket.IPPROTO_TCP, 25, 1 << 17)
                writer.get_extra_info('socket').setsockopt(socket.IPPROTO_TCP, 13, b'bbr')
            with self.pace.busy():
                while first < end:
                    data = await on_disk(os.pread, file, min(self.pace.piece(), end - first), first)
                    if not data:  # it has become shorter: the browser sees that something is missing
                        return
                    writer.write(data)
                    await writer.drain()
                    first += len(data)
                    await self.pace.take(len(data))
        finally:
            os.close(file)

    async def by_udp(self, reader, writer, path, headers):
        if not udp.Udp.possible() or self.sending >= AT_ONCE:
            raise Refused(503)
        file = await on_disk(opened, path)
        self.sending += 1
        way = None
        try:
            if not await self.gateway.upgrade(writer, headers):
                return
            web = self.gateway.socket(reader, writer)
            way = udp.Udp(web.send, lambda _: None, file)
            way.way = 'direct'      # through the relay only if the user says so: there is a limit to that
            await web.send(f'size {os.fstat(file).st_size}')
            await web.send(way.invitation())
            with self.pace.busy(lambda rate: way.give('p', struct.pack('<Q', int(rate)))):
                way.paced = lambda: struct.pack('<Q', int(self.pace.rate))
                while (text := await web.receive()) is not None:
                    if text.startswith('~ '):
                        way.heard(text)
        finally:
            self.sending -= 1
            if way:
                way.close()
            os.close(file)

    # ---- from the browser ----
    async def taken(self, web, asked):
        try:
            await self.put(web, asked)
        except (ConnectionError, asyncio.IncompleteReadError):
            raise
        except (OSError, ValueError, Refused) as e:
            await web.send(f'no {why(e)}')
            with contextlib.suppress(asyncio.TimeoutError):  # what is on its way: closed before that has come, the connection would take the reason along
                await asyncio.wait_for(self.rest(web), 5)

    async def rest(self, web):
        while await web.receive(True) is not None:
            pass

    async def put(self, web, asked):
        id, name, path = asked.get('id', ''), allowed(asked.get('name', '')), asked.get('path', '')
        if not re.fullmatch('[0-9a-f]{32}', id) or not re.fullmatch('[0-9]{1,15}', asked.get('size', '')):
            raise Refused(400)
        size = int(asked['size'])
        while id in self.coming:  # the browser has lost that connection, which is not known here yet
            self.coming[id].writer.transport.abort()
            await asyncio.sleep(0.05)
        if id in self.done:
            return await web.send(f'name {self.done[id]}')
        self.coming[id] = web
        try:
            os.close(await on_disk(opened, path, True))
            file = await on_disk(self.begun, id, size)
            try:
                at = os.fstat(file).st_size
                await web.send(f'at {at}')
                while at < size:
                    data = await asyncio.wait_for(web.receive(True), 60)
                    if data is None:
                        return
                    if at + len(data) > size:
                        raise Refused(400)
                    await on_disk(written, file, data)
                    at += len(data)
                    await web.send(f'at {at}')
            finally:
                os.close(file)
            self.done[id] = name = await on_disk(put_there, self.uploads / id, path, name)
            await web.send(f'name {name}')
        except asyncio.TimeoutError:
            pass
        except OSError as e:
            if why(e) == 507:
                (self.uploads / id).unlink(missing_ok=True)
            raise
        finally:
            del self.coming[id]

    def begun(self, id, size):
        self.uploads.mkdir(mode=0o700, exist_ok=True)
        if not (self.uploads / id).exists():
            for old in self.uploads.iterdir():
                with contextlib.suppress(OSError):
                    if old.name not in self.coming and time.time() - old.stat().st_mtime > FORGOTTEN:
                        old.unlink()
            if size > room(self.uploads):
                raise Refused(507)
        return os.open(self.uploads / id, os.O_WRONLY | os.O_CREAT | os.O_APPEND | os.O_CLOEXEC | os.O_NOFOLLOW, 0o644)


def written(file, data):
    data = memoryview(data)
    while data:
        data = data[os.write(file, data):]
