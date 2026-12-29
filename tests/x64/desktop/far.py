#!/usr/bin/env python3
"""How many pictures a second the gateway shows to someone far away, and how old they are: a viewer without a browser, behind a
line with a delay and a bandwidth, looks at the film of stand_in.py. At first the pictures are sent as they are: this is about how
many are on the way. Then they are packed (pntpicture), and on a slow line they have to become rougher instead of fewer.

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

# The same for pictures that are packed, without their age.
PACKED = [(0.1, 0, 50), (0.1, 6, 50), (0.1, 2, 45)]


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


async def look(cookie, delay, megabits, packed=False):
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
            if packed:
                say('a')
                now = time.monotonic()
                if first is None:
                    say('k 122 0')
                first, sent = first or now, sent + n
                if now - first > 5:  # once it has found out how the line is
                    ages.append(0)
                    last = last or now
                if now - first > 10:
                    break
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
    if packed:
        return len(ages) / (now - last), sent / (now - first) / 125000
    ages = ages[len(ages) // 4:]  # once it has found out how the line is
    rate = len(ages) / (last - first) * 4 / 3
    ages.sort()
    return rate, ages[len(ages) // 2], ages[len(ages) * 95 // 100], sent / (last - first) / 125000


async def main():
    failed = False
    for delay, megabits, fewest, *oldest in LINES + PACKED:
        packed = not oldest
        host = subprocess.Popen([sys.executable, HERE / 'stand_in.py', NAME], stdout=subprocess.DEVNULL)
        gateway = subprocess.Popen([sys.executable, GATEWAY, NAME, '--port', str(PORT)], env=dict(os.environ, WEBNT_PASSWORD='p' * 12, WEBNT_COOKIE='c', WEBNT_UDP='0', WEBNT_PICTURES=str(int(packed))),
                                   stderr=subprocess.DEVNULL)
        try:
            for _ in range(100):
                try:
                    urllib.request.build_opener(urllib.request.ProxyHandler({})).open(f'http://127.0.0.1:{PORT}/').read()
                    break
                except OSError:
                    await asyncio.sleep(0.1)
            rate, *ages, used = await look(COOKIE, delay, megabits, packed)
        finally:
            gateway.kill()
            host.kill()
            gateway.wait()
            host.wait()
        good = rate >= fewest and (packed or ages[0] <= oldest[0])
        failed |= not good
        print(f'{"ok     " if good else "FAILED "} {delay * 1000:3.0f} ms, {megabits or "any"} Mbit/s: {rate:4.1f} pictures a second, '
              + ('packed' if packed else f'{ages[0]:.0f} ms old, 95 % below {ages[1]:.0f} ms') + f', {used:.1f} Mbit/s used', flush=True)
    sys.exit(failed)


if __name__ == '__main__':
    asyncio.run(main())
