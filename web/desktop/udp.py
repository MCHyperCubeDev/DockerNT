"""The way to a page over UDP, next to its connections over TCP: pntudp (web/udp/main.go) does WebRTC with the browser (udp.js).

Whether there is one is only known when something has come through, and it may end at any time. So nothing depends on it: what is small
goes both ways at once, and what comes first counts (gateway.py, Twin); sound too, until the page says that it hears it here. A picture
goes one way (gateway.py, Twin.judge), and over TCP after all when it does not arrive.
"""
import asyncio
import collections
import contextlib
import json
import os
import statistics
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

    def __init__(self, tell, take, file=None, arrived=None, gone=None):
        """tell: takes a line for the page; take: what is small that came from it. file: this is only for that one (files.py).
        arrived: this is for pictures (web/udp/pictures.go), and that is told the stream and the number of each that the page has. gone: the same when it has been sent."""
        self.file, self.paced, self.arrived, self.gone = file, None, arrived, gone
        self.tell, self.take = tell, take
        self.up = False
        self.lately = collections.deque(maxlen=40)  # seconds there and back, for 10 seconds
        self.process = self.reading = None
        self.relayed = False
        self.way = 'auto'       # that the user has chosen: that, or direct, relay or tcp
        self.lines, self.working = collections.deque(maxlen=200), None  # what the page has said, until it is done

    async def start(self):
        if self.process and self.process.returncode is None:
            return
        if self.reading:
            await asyncio.gather(self.reading, return_exceptions=True)
        relays = [] if self.way == 'direct' else await self.the_relay().there()
        if self.way == 'tcp' or self.way == 'relay' and not relays:
            return
        env = {**os.environ, **({'WEBNT_UDP_RELAYED': '1'} if self.way == 'relay' else {}), **({'WEBNT_UDP_PICTURES': '1'} if self.arrived else {})}
        command, kept = [PROGRAM, ','.join(SERVERS)], ()
        if self.file is not None:  # the desktop comes first
            command, kept = ['nice', '-n', '10', *command, str(self.file)], (self.file,)
        self.process = await asyncio.create_subprocess_exec(*command, stdin=asyncio.subprocess.PIPE, stdout=asyncio.subprocess.PIPE, env=env, pass_fds=kept)
        self.give('t', json.dumps(relays).encode())
        if self.paced:
            self.give('p', self.paced())
        self.reading = asyncio.ensure_future(self.read())

    def invitation(self):
        """For the page: whether there is a relay for it, and who tells it its own address."""
        return f'~ s {int(self.the_relay().wanted)} {",".join(SERVERS)}'

    def heard(self, text):
        """Does what the page says, one after the other. Nobody waits for that: Cloudflare may take seconds to answer."""
        self.lines.append(text)
        if not self.working or self.working.done():
            self.working = asyncio.ensure_future(self.work())

    async def work(self):
        while self.lines:
            with contextlib.suppress(OSError):  # then there is only TCP
                await self.do(self.lines.popleft())

    async def do(self, text):
        """What the page says over TCP to get here: ~, o or c, and an offer or an address as JSON; or w and the way that it is to take."""
        _, kind, what = (text.split(' ', 2) + ['', ''])[:3]
        if kind == 'w' and what in ('auto', 'direct', 'relay', 'tcp'):
            if what != self.way:
                self.way, self.up = what, False
                if self.process and self.process.returncode is None:  # the next offer starts another one
                    self.process.kill()
                    await self.process.wait()
            return
        if kind not in ('o', 'c') or len(what) > 1 << 16:
            return
        try:
            what = json.loads(what)
        except ValueError:
            return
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
                elif kind == 'f':
                    self.gone(*struct.unpack('<HI', body))
                elif kind == 'k':
                    self.arrived(*struct.unpack('<HI', body))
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
        """Whether it is there, and takes about as long as TCP does, or less. Where the user has chosen it, it may take somewhat longer."""
        if not self.up or not self.lately:
            return False
        if statistics.median(self.lately) > away * 2 + 0.2:  # things wait on it
            return False
        return self.way != 'auto' or min(self.lately) <= away * 1.25 + 0.03

    def small(self, message):
        if self.up:
            self.give('s', message)

    def picture(self, stream, number, data):
        self.give('P', struct.pack('<HI', stream, number) + data)

    def sound(self, packet):
        if self.up:
            self.give('a', packet)

    def close(self):
        if self.working:
            self.working.cancel()
        if self.reading:
            self.up = False
            self.reading.cancel()
        if self.process:
            with contextlib.suppress(ProcessLookupError):
                self.process.kill()
