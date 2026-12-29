"""The way to a page over UDP, next to its connections over TCP: pntudp (web/udp/main.go) does WebRTC with the browser (udp.js).

Whether there is one is only known when something has come through, and it may end at any time. So nothing depends on it: what is small
goes both ways at once, and what comes first counts (gateway.py, Twin); sound too, until the page says that it hears it here; pictures
take the better way, and go again over TCP when they do not arrive.
"""
import asyncio
import collections
import contextlib
import json
import os
import struct
import time
from pathlib import Path

from direct import SERVERS
from relay import Relay

HERE = Path(__file__).resolve().parent
PROGRAM = next((str(f) for f in (HERE.parents[1] / 'pntudp', HERE.parents[1] / 'build/linux-x64/pntudp') if os.access(f, os.X_OK)), None)
SMALL, PICTURES = 0, 1    # the two connections


class Udp:
    relay = None   # one for all of them, since it is counted

    @classmethod
    def possible(cls):
        return bool(PROGRAM) and os.environ.get('WEBNT_UDP') != '0'

    @classmethod
    def the_relay(cls):
        cls.relay = cls.relay or Relay()
        return cls.relay

    def __init__(self, tell, take, changed):
        """tell: takes a line for the page; take: what is small that came from it; changed: is called when a connection comes or goes."""
        self.tell, self.take, self.changed = tell, take, changed
        self.up = [False, False]
        self.wait = [0.0, 0.0]    # seconds there and back
        self.lately = [collections.deque(maxlen=40), collections.deque(maxlen=40)]  # the same, for 10 seconds
        self.since = [0.0, 0.0]
        self.process = self.reading = None
        self.relayed = [False, False]
        self.starting = asyncio.Lock()

    async def start(self):
        async with self.starting:
            if self.process and self.process.returncode is None:
                return
            if self.reading:
                await asyncio.gather(self.reading, return_exceptions=True)
            relays = await self.the_relay().there()
            self.process = await asyncio.create_subprocess_exec(PROGRAM, ','.join(SERVERS), stdin=asyncio.subprocess.PIPE, stdout=asyncio.subprocess.PIPE)
            self.give(0, 't', json.dumps(relays).encode())
            self.reading = asyncio.ensure_future(self.read())

    async def heard(self, text):
        """What the page says over TCP to get here: ~, the connection, o or c, and an offer or an address as JSON."""
        _, number, kind, what = (text.split(' ', 3) + ['', '', ''])[:4]
        if number not in ('0', '1') or kind not in ('o', 'c') or len(what) > 1 << 16:
            return
        try:
            what = json.loads(what)
        except ValueError:
            return
        with contextlib.suppress(OSError):  # then there is only TCP
            if kind == 'o':
                await self.start()
            self.give(int(number), kind, (str(what) if kind == 'o' else json.dumps(what)).encode())

    def give(self, side, kind, body):
        if self.process and self.process.returncode is None and not self.process.stdin.is_closing():
            self.process.stdin.write(struct.pack('<IBB', len(body) + 2, side, ord(kind)) + body)

    async def read(self):
        out = self.process.stdout
        try:
            while True:
                size, side, kind = struct.unpack('<IBB', await out.readexactly(6))
                body = await out.readexactly(size - 2)
                kind = chr(kind)
                if kind == 's':
                    self.take(body.decode('utf-8', 'replace'))
                elif kind == 'u':
                    self.wait[side] = float(body) / 1000
                    self.lately[side].append(self.wait[side])
                    if not self.up[side]:
                        self.up[side], self.since[side] = True, time.monotonic()
                        self.changed()
                elif kind == 'r':  # so many bytes through the relay, both ways, since the last time
                    count, still = struct.unpack('<QB', body)
                    if self.relayed[side] != bool(still):
                        self.relayed[side] = bool(still)
                        if side == SMALL:
                            await self.tell(f'~ r {still}')
                    if not self.the_relay().used(count):
                        self.process.kill()  # the page tries again, and then there is none
                elif kind == 'd':
                    self.up[side] = False
                    self.changed()
                else:
                    text = body.decode()
                    await self.tell(f'~ {side} {kind} {json.dumps(text) if kind == "o" else text}')
        except asyncio.IncompleteReadError:
            pass
        finally:
            self.relayed = [False, False]
            if any(self.up):
                self.up = [False, False]
                self.changed()

    def least(self, side):
        return min(self.lately[side], default=float('inf'))

    def small(self, message):
        if self.up[SMALL]:
            self.give(SMALL, 's', message)

    def sound(self, packet):
        if self.up[SMALL]:
            self.give(SMALL, 'a', packet)

    def picture(self, number, data):
        self.give(PICTURES, 'p', struct.pack('<I', number & 0xFFFFFFFF) + data)

    def close(self):
        if self.reading:
            self.up = [False, False]
            self.reading.cancel()
        if self.process:
            with contextlib.suppress(ProcessLookupError):
                self.process.kill()
