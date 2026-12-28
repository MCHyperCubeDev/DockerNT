#!/usr/bin/env python3
"""How many pictures a second the gateway shows to someone far away, and how old they are: a viewer without a browser, behind a
line with a delay and a bandwidth, looks at the film of stand_in.py. The pictures are sent as they are: this is about how many
are on the way, and pictures.py about how they are packed.

    tests/x64/desktop/far.py [gateway.py]
"""
import asyncio
import hmac
import os
import struct
import subprocess
import sys
import time
import urllib.request
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent


GATEWAY = sys.argv[1] if len(sys.argv) > 1 else HERE.parents[2] / 'web/desktop/gateway.py'
PORT, NAME = 20000 + os.getpid() % 20000, f'webnt-far-{os.getpid()}'
# Round trip in seconds, megabits a second, then the fewest pictures a second and the greatest age (median) in ms.
LINES = [(0.0, 0, 50, 40), (0.05, 0, 45, 80), (0.1, 0, 40, 110), (0.2, 0, 35, 170), (0.1, 20, 20, 260), (0.05, 8, 7, 450)]


async def pipe(reader, writer, delay, rate):
    """Passes on what comes, later by delay, and no faster than rate bytes a second."""
    queue = asyncio.Queue()

    async def take():
        free = 0.0
        while data := await reader.read(4096):
            free = max(free, time.monotonic()) + (len(data) / rate if rate else 0)
            await queue.put((free + delay, data))
            if free - time.monotonic() > 0.1:  # the buffer of a router
                await asyncio.sleep(free - time.monotonic() - 0.1)
        await queue.put((0, b''))

    taking = asyncio.ensure_future(take())
    try:
        while (item := await queue.get())[1]:
            await asyncio.sleep(max(0, item[0] - time.monotonic()))
            writer.write(item[1])
            await writer.drain()
    except OSError:
        pass
    finally:
        taking.cancel()
        writer.close()


END = int(time.time()) + 3600
COOKIE = f'webnt={END}.' + hmac.new(b'c', str(END).encode(), 'sha256').hexdigest()


async def look(cookie, delay, megabits):
    async def through(reader, writer):
        far_reader, far_writer = await asyncio.open_connection('127.0.0.1', PORT)
        await asyncio.gather(pipe(reader, far_writer, delay / 2, 0), pipe(far_reader, writer, delay / 2, megabits * 125000))

    line = await asyncio.start_server(through, '127.0.0.1', PORT + 1)
    reader, writer = await asyncio.open_connection('127.0.0.1', PORT + 1, limit=1 << 24)
    writer.write((f'GET /session HTTP/1.1\r\nHost: x\r\nOrigin: http://x\r\nCookie: {cookie}\r\nUpgrade: websocket\r\n'
                  'Sec-WebSocket-Key: x\r\n\r\n').encode())
    await reader.readuntil(b'\r\n\r\n')

    def say(text):  # as a browser does, masked, with zeros
        writer.write(bytes([0x81, 0x80 | len(text), 0, 0, 0, 0]) + text.encode())

    ages, first, last, sent = [], None, None, 0
    say('z 640 480')
    try:
        while True:
            kind, n = await asyncio.wait_for(reader.readexactly(2), 4)
            if n == 126:
                n, = struct.unpack('>H', await reader.readexactly(2))
            elif n == 127:
                n, = struct.unpack('>Q', await reader.readexactly(8))
            data = await reader.readexactly(n)
            if kind & 15 != 2:
                continue
            x, y, w, h, _, strips = struct.unpack_from('<6H', data)
            pixels = zlib.decompressobj().decompress(data[12 + 4 * strips:])
            say('a')
            if (w, h) == (640, 480):
                say('k 121 0')
                continue
            now = time.monotonic()
            first, last, sent = first or now, now, sent + n
            ages.append(now * 1000 - struct.unpack_from('<Q', pixels)[0])
            if now - first > 7:
                break
    except asyncio.TimeoutError:
        pass
    writer.close()
    line.close()
    ages = ages[len(ages) // 4:]  # once it has found out how the line is
    rate = len(ages) / (last - first) * 4 / 3
    ages.sort()
    return rate, ages[len(ages) // 2], ages[len(ages) * 95 // 100], sent / (last - first) / 125000


async def main():
    failed = False
    for delay, megabits, fewest, oldest in LINES:
        host = subprocess.Popen([sys.executable, HERE / 'stand_in.py', NAME], stdout=subprocess.DEVNULL)
        gateway = subprocess.Popen([sys.executable, GATEWAY, NAME, '--port', str(PORT)], env=dict(os.environ, WEBNT_PASSWORD='p' * 12, WEBNT_COOKIE='c', WEBNT_PICTURES='0'),
                                   stderr=subprocess.DEVNULL)
        try:
            for _ in range(100):
                try:
                    urllib.request.build_opener(urllib.request.ProxyHandler({})).open(f'http://127.0.0.1:{PORT}/').read()
                    break
                except OSError:
                    await asyncio.sleep(0.1)
            rate, age, late, used = await look(COOKIE, delay, megabits)
        finally:
            gateway.kill()
            host.kill()
            gateway.wait()
            host.wait()
        good = rate >= fewest and age <= oldest
        failed |= not good
        print(f'{"ok     " if good else "FAILED "} {delay * 1000:3.0f} ms, {megabits or "any"} Mbit/s: {rate:4.1f} pictures a second, '
              f'{age:.0f} ms old, 95 % below {late:.0f} ms, {used:.1f} Mbit/s used', flush=True)
    sys.exit(failed)


if __name__ == '__main__':
    asyncio.run(main())
