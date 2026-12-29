"""The way to a page over UDP, next to its connections over TCP: pntudp (web/udp/main.go) does WebRTC with the browser (udp.js).

Whether there is one is only known when something has come through, and it may end at any time. So nothing depends on it: what is small
goes both ways at once, and what comes first counts (gateway.py, Twin); sound too, until the page says that it hears it here. Pictures
only go over TCP.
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


class Udp:
    relay = None   # one for all of them, since it is counted

    @classmethod
    def possible(cls):
        return bool(PROGRAM) and os.environ.get('WEBNT_UDP') != '0'

    @classmethod
    def the_relay(cls):
        cls.relay = cls.relay or Relay()
        return cls.relay

    def __init__(self, tell, take):
        """tell: takes a line for the page; take: what is small that came from it."""
        self.tell, self.take = tell, take
        self.up = False
        self.lately = collections.deque(maxlen=40)  # seconds there and back, for 10 seconds
        self.process = self.reading = None
        self.relayed = False
        self.starting = asyncio.Lock()

    async def start(self):
        async with self.starting:
            if self.process and self.process.returncode is None:
                return
            if self.reading:
                await asyncio.gather(self.reading, return_exceptions=True)
            relays = await self.the_relay().there()
            self.process = await asyncio.create_subprocess_exec(PROGRAM, ','.join(SERVERS), stdin=asyncio.subprocess.PIPE, stdout=asyncio.subprocess.PIPE)
            self.give('t', json.dumps(relays).encode())
            self.reading = asyncio.ensure_future(self.read())

    async def heard(self, text):
        """What the page says over TCP to get here: ~, o or c, and an offer or an address as JSON."""
        _, kind, what = (text.split(' ', 2) + ['', ''])[:3]
        if kind not in ('o', 'c') or len(what) > 1 << 16:
            return
        try:
            what = json.loads(what)
        except ValueError:
            return
        with contextlib.suppress(OSError):  # then there is only TCP
            if kind == 'o':
                await self.start()
            self.give(kind, (str(what) if kind == 'o' else json.dumps(what)).encode())

    def give(self, kind, body):
        if self.process and self.process.returncode is None and not self.process.stdin.is_closing():
            self.process.stdin.write(struct.pack('<IB', len(body) + 1, ord(kind)) + body)

    async def read(self):
        out = self.process.stdout
        try:
            while True:
                size, kind = struct.unpack('<IB', await out.readexactly(5))
                body = await out.readexactly(size - 1)
                kind = chr(kind)
                if kind == 's':
                    self.take(body.decode('utf-8', 'replace'))
                elif kind == 'u':
                    self.lately.append(float(body) / 1000)
                    self.up = True
                elif kind == 'r':  # so many bytes through the relay, both ways, since the last time
                    count, still = struct.unpack('<QB', body)
                    if self.relayed != bool(still):
                        self.relayed = bool(still)
                        await self.tell(f'~ r {still}')
                    if not self.the_relay().used(count):
                        self.process.kill()  # the page tries again, and then there is none
                elif kind == 'd':
                    self.up = False
                    self.lately.clear()
                else:
                    text = body.decode()
                    await self.tell(f'~ {kind} {json.dumps(text) if kind == "o" else text}')
        except asyncio.IncompleteReadError:
            pass
        finally:
            self.relayed = self.up = False
            self.lately.clear()

    def quick(self, away):
        """Whether it is there, and takes about as long as TCP does, or less."""
        return self.up and min(self.lately, default=float('inf')) <= away * 1.25 + 0.03

    def small(self, message):
        if self.up:
            self.give('s', message)

    def sound(self, packet):
        if self.up:
            self.give('a', packet)

    def close(self):
        if self.reading:
            self.up = False
            self.reading.cancel()
        if self.process:
            with contextlib.suppress(ProcessLookupError):
                self.process.kill()
