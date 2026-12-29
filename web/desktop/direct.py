"""Whether a browser and this computer can reach each other with UDP, past whatever is between them: what WebRTC and VPNs such as
Tailscale need, to do without TCP. Only a look at it, from the page of the settings (web/ui/direct.js): the desktop goes that way by udp.py.

A server on the Internet (STUN, RFC 8489) tells both sides from which address their packets come. Then both send to the other's until
something gets through, as WebRTC does it (ICE, RFC 8445). The browser does its part by itself; this is the other one, as far as it is
needed to be answered. Then packets are counted, and timed.
"""
import asyncio
import hmac
import ipaddress
import json
import os
import secrets
import socket
import struct
import time
import zlib

SERVERS = [s for s in os.environ.get('WEBNT_STUN', 'stun.cloudflare.com:3478,stun.l.google.com:19302').split(',') if s]
ALSO = [] if 'WEBNT_STUN' in os.environ else ['stun.cloudflare.com:443']  # for the browser: some networks do not let it reach the others
MAGIC = 0x2112A442
REQUEST, SUCCESS = 0x0001, 0x0101
USERNAME, INTEGRITY, MAPPED, PRIORITY, FINGERPRINT, CONTROLLED = 0x0006, 0x0008, 0x0020, 0x0024, 0x8028, 0x8029
TRIES = 200               # packets that are timed
EVERY = 0.02              # s between them
PATIENCE = 12             # s until it is given up


def attribute(kind, value):
    return struct.pack('>HH', kind, len(value)) + value + bytes(-len(value) % 4)


def message(kind, ident, attributes=b'', key=None):
    def head(more):
        return struct.pack('>HHI', kind, len(attributes) + more, MAGIC) + ident
    if key is not None:
        attributes += attribute(INTEGRITY, hmac.digest(key.encode(), head(24) + attributes, 'sha1'))
        attributes += attribute(FINGERPRINT, struct.pack('>I', zlib.crc32(head(8) + attributes) ^ 0x5354554E))
    return head(0) + attributes


def parsed(data):
    """Kind, number, {attribute: value} and where the signature is; None if it is something else."""
    if len(data) < 20 or data[0] > 3:
        return None
    kind, size, magic = struct.unpack_from('>HHI', data)
    if magic != MAGIC or size != len(data) - 20:
        return None
    found, signed, at = {}, None, 20
    while at + 4 <= len(data):
        name, length = struct.unpack_from('>HH', data, at)
        if name == INTEGRITY:
            signed = at
        found.setdefault(name, data[at + 4:at + 4 + length])
        at += 4 + length + (-length % 4)
    return kind, data[8:20], found, signed


def signed_with(data, at, value, key):
    return at is not None and hmac.compare_digest(
        hmac.digest(key.encode(), data[:2] + struct.pack('>H', at + 24 - 20) + data[4:at], 'sha1'), value)


def mapped(ident, address):
    ip = int.from_bytes(ipaddress.ip_address(address[0]).packed, 'big')
    size, family = (4, 1) if ip < 1 << 32 and ':' not in address[0] else (16, 2)
    mask = int.from_bytes((struct.pack('>I', MAGIC) + ident)[:size], 'big')
    return struct.pack('>BBH', 0, family, address[1] ^ MAGIC >> 16) + (ip ^ mask).to_bytes(size, 'big')


def unmapped(ident, value):
    size = len(value) - 4
    mask = int.from_bytes((struct.pack('>I', MAGIC) + ident)[:size], 'big')
    return str(ipaddress.ip_address((int.from_bytes(value[4:], 'big') ^ mask).to_bytes(size, 'big'))), struct.unpack_from('>H', value, 2)[0] ^ MAGIC >> 16


class Side(asyncio.DatagramProtocol):
    """Our side, with IPv4 or IPv6."""

    def __init__(self, name, password):
        self.name, self.password = name, password
        self.waiting = {}         # by number: requests that have not been answered
        self.heard = asyncio.Queue()  # addresses from which the browser has asked

    def connection_made(self, transport):
        self.transport = transport

    def error_received(self, error):
        pass

    def datagram_received(self, data, address):
        what = parsed(data)
        if not what:
            return
        kind, ident, found, signed = what
        if kind == SUCCESS and ident in self.waiting:
            if not self.waiting[ident].done():
                self.waiting[ident].set_result((time.monotonic(), found))
        elif kind == REQUEST and found.get(USERNAME, b'').startswith(self.name.encode() + b':') and signed_with(data, signed, found[INTEGRITY], self.password):
            self.transport.sendto(message(SUCCESS, ident, attribute(MAPPED, mapped(ident, address)), self.password), address)
            self.heard.put_nowait(address)

    async def ask(self, address, attributes=b'', key=None, wait=1.0):
        """How many seconds the answer took, and what it says; None when there is none."""
        ident, future = secrets.token_bytes(12), asyncio.get_running_loop().create_future()
        self.waiting[ident] = future
        try:
            begin = time.monotonic()
            self.transport.sendto(message(REQUEST, ident, attributes, key), address)
            end, found = await asyncio.wait_for(future, wait)
            return end - begin, ident, found
        except (asyncio.TimeoutError, OSError):
            return None
        finally:
            del self.waiting[ident]

    async def outside(self, server, family):
        """The address that a server sees."""
        host, _, port = server.rpartition(':')
        try:
            address = (await asyncio.wait_for(asyncio.get_running_loop().getaddrinfo(host, int(port), family=family, type=socket.SOCK_DGRAM), 4))[0][4]
        except (OSError, asyncio.TimeoutError):
            return None
        for _ in range(3):
            if (answer := await self.ask(address)) and MAPPED in answer[2]:
                return unmapped(answer[1], answer[2][MAPPED])
        return None


def own(family, there):
    """Our address in the network that we are in ourselves. Nothing is sent."""
    with socket.socket(family, socket.SOCK_DGRAM) as s:
        try:
            s.connect((there, 9))
            return s.getsockname()[0]
        except OSError:
            return None


async def look(web, relay):
    """web: the connection to the page (gateway.py, WebSocket); relay: relay.py."""
    name, password = secrets.token_hex(4), secrets.token_hex(16)
    sides, tasks = [], set()
    peer, reached = {}, asyncio.get_running_loop().create_future()

    async def say(**what):
        await web.send(json.dumps(what))

    def begin(work):
        tasks.add(task := asyncio.ensure_future(work))
        task.add_done_callback(tasks.discard)

    async def knock(side, address):
        """Until an answer comes. What we send also opens the way for what the browser sends."""
        greeting = attribute(USERNAME, f'{peer["name"]}:{name}'.encode()) + attribute(PRIORITY, struct.pack('>I', 1862270975)) + attribute(CONTROLLED, bytes(8))
        for _ in range(PATIENCE * 4):
            if reached.done():
                return
            if await side.ask(address, greeting, peer['password'], 0.25) and not reached.done():
                reached.set_result((side, address, greeting))

    async def listen(side):
        known = set()
        while True:
            address = await side.heard.get()
            if address[:2] not in known and len(known) < 20 and peer:
                known.add(address[:2])
                begin(knock(side, address))

    async def gather(side, family):
        there = [a for a in await asyncio.gather(*(side.outside(s, family) for s in SERVERS)) if a]
        port = side.transport.get_extra_info('sockname')[1]
        inside = own(family, '192.0.2.1' if family == socket.AF_INET else '2001:db8::1')
        seen = {a for a in there} | ({(inside, port)} if inside else set())
        for ip, number in sorted(seen):
            await say(candidate=f'candidate:1 1 udp {1677729535 if (ip, number) in there else 2113937151} {ip} {number} typ host')
        return {'udp': bool(there), 'steady': len(set(there)) == 1 if len(there) > 1 else None, 'inside': inside in {a[0] for a in there}}

    async def measure():
        side, address, greeting = await reached
        await say(reached=True)
        waits = []
        for _ in range(TRIES):
            waits.append(asyncio.ensure_future(side.ask(address, greeting, peer['password'], 2)))
            await asyncio.sleep(EVERY)
        came = sorted(a[0] * 1000 for a in await asyncio.gather(*waits) if a)
        await say(sent=TRIES, came=len(came), median=came[len(came) // 2] if came else None, slow=came[int((len(came) - 1) * 0.95)] if came else None)

    try:
        loop = asyncio.get_running_loop()
        for family, any_address in ((socket.AF_INET, '0.0.0.0'), (socket.AF_INET6, '::')):
            try:
                sock = socket.socket(family, socket.SOCK_DGRAM)
                if family == socket.AF_INET6:
                    sock.setsockopt(socket.IPPROTO_IPV6, socket.IPV6_V6ONLY, 1)
                sock.setblocking(False)
                sock.bind((any_address, 0))
                _, side = await loop.create_datagram_endpoint(lambda: Side(name, password), sock=sock)
            except OSError:
                continue
            sides.append((side, family))
            begin(listen(side))
        await say(name=name, password=password, servers=SERVERS + ALSO)

        async def ours():
            found = await asyncio.gather(*(gather(side, family) for side, family in sides))
            four = next((f for f, (_, family) in zip(found, sides) if family == socket.AF_INET), {})
            await say(udp=four.get('udp', False), steady=four.get('steady'), open=four.get('inside', False), six=any(f['udp'] for f, (_, family) in zip(found, sides) if family == socket.AF_INET6))
        async def relays():
            there = bool(await relay.there())
            await say(relay=('yes' if there else 'full' if relay.bytes >= relay.most > 0 else 'no') if relay.wanted else 'off', relayed=relay.bytes)
        begin(ours())
        begin(relays())
        begin(measure())
        count = 0
        while (text := await web.receive()) is not None:
            what = json.loads(text)
            if 'echo' in what:
                await say(echo=what['echo'])
            elif 'name' in what:
                peer.update(name=str(what['name'])[:256], password=str(what['password'])[:256])
            elif 'ip' in what and peer and (count := count + 1) <= 20:
                try:
                    ip = ipaddress.ip_address(what['ip'])
                except ValueError:
                    continue  # a name that only the browser's own network knows
                for side, family in sides:
                    if (family == socket.AF_INET) == (ip.version == 4) and not (ip.is_loopback or ip.is_multicast or ip.is_unspecified or ip.is_link_local):
                        begin(knock(side, (str(ip), int(what['port']) & 0xFFFF)))
    except (ValueError, KeyError, TypeError):
        pass  # not our page
    finally:
        for task in list(tasks):
            task.cancel()
        await asyncio.gather(*tasks, return_exceptions=True)
        if not reached.done():
            reached.cancel()
        for side, _ in sides:
            side.transport.close()
