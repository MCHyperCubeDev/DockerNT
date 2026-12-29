"""A relay (TURN, RFC 8656) for where the browser and this computer cannot reach each other with UDP, as from many mobile networks. Off, unless
whoever runs this has one, and says so in the environment:

    WEBNT_TURN_KEY_ID, WEBNT_TURN_KEY    a TURN key of Cloudflare Realtime: its number and its secret
    WEBNT_TURN                           or any other: "HOST:PORT USER PASSWORD"
    WEBNT_TURN_GB                        after how many GB in a month it is not used any more, 950

Only pntudp uses it, and what gives access to it stays here: the browser sends to the relay's address as it would to ours. So all that
goes through it is counted, both ways. The count is kept in the file WEBNT_RELAYED; where that cannot be written, there is no relay.
"""
import asyncio
import json
import os
import re
import sys
import time
import urllib.request

CLOUDFLARE = 'https://rtc.live.cloudflare.com/v1/turn/keys/{}/credentials/generate-ice-servers'
LASTS = 172800          # seconds that what we ask for is good; it is asked for again after half of them
SEVERAL = 1 << 20       # bytes after which the count is written


def month():
    return time.strftime('%Y-%m', time.gmtime())


class Relay:
    def __init__(self, env=os.environ):
        self.key, self.secret, self.other = (env.get(name, '').strip() for name in ('WEBNT_TURN_KEY_ID', 'WEBNT_TURN_KEY', 'WEBNT_TURN'))
        self.file = env.get('WEBNT_RELAYED', 'relayed.json')
        self.month, self.bytes, self.written = month(), 0, 0
        self.servers, self.until, self.asking = [], 0.0, asyncio.Lock()
        self.trouble = self.said = ''
        try:
            self.most = float(env.get('WEBNT_TURN_GB') or 950) * 1e9
        except ValueError:
            self.most = 950e9
        if not self.wanted:
            return
        try:
            with open(self.file) as f:
                was = json.load(f)
            if was['month'] == self.month:
                self.bytes = self.written = int(was['bytes'])
        except FileNotFoundError:
            pass
        except (OSError, ValueError, KeyError, TypeError) as error:
            self.failed(f'{self.file} cannot be read ({error}); remove it to count from 0')
            self.most = 0
        self.write()

    @property
    def wanted(self):
        return bool(self.key and self.secret or self.other)

    def failed(self, why):
        if why != self.trouble:
            print(f'No relay for UDP: {why}', file=sys.stderr, flush=True)
        self.trouble = why

    def write(self):
        try:
            with open(self.file + '.new', 'w') as f:
                json.dump({'month': self.month, 'bytes': self.bytes}, f)
            os.replace(self.file + '.new', self.file)
            self.written = self.bytes
        except OSError as error:
            self.failed(f'{self.file} cannot be written ({error.strerror})')
            self.most = 0

    def used(self, count):
        """So many bytes more went through it. Whether it may still be used."""
        if month() != self.month:
            self.month, self.bytes, self.written = month(), 0, -SEVERAL
        self.bytes += count
        if self.bytes - self.written >= SEVERAL or self.bytes >= self.most > self.written:
            self.write()
        if self.bytes >= self.most > 0 and self.said != self.month:
            self.said = self.month
            print(f'The relay for UDP has had {self.bytes / 1e9:.0f} GB in {self.month}: TCP until next month.', file=sys.stderr, flush=True)
        return self.bytes < self.most

    def ask(self):
        request = urllib.request.Request(CLOUDFLARE.format(self.key), json.dumps({'ttl': LASTS}).encode(),
                                         {'Authorization': f'Bearer {self.secret}', 'Content-Type': 'application/json', 'User-Agent': 'dockerNT'})
        with urllib.request.urlopen(request, timeout=8) as answer:
            return json.load(answer)['iceServers']

    async def there(self):
        """The relay for pntudp, as WebRTC says it; [] when there is none, or no more this month."""
        if not self.wanted or not self.used(0):
            return []
        if self.other:
            host, name, password = (self.other.split() + ['', ''])[:3]
            return [{'urls': [f'turn:{host}?transport=udp'], 'username': name, 'credential': password}]
        async with self.asking:
            if time.monotonic() < self.until:
                return self.servers
            try:
                if not re.fullmatch(r'\w+', self.key):
                    raise ValueError('the key ID is not one')
                found = await asyncio.get_running_loop().run_in_executor(None, self.ask)
                # Port 53 and the ways over TCP are for others: ours is let out, or there is no use in it.
                self.servers = [{'urls': urls, 'username': str(one['username']), 'credential': str(one['credential'])} for one in found if 'credential' in one
                                and (urls := [u for u in one['urls'] if re.fullmatch(r'turn:[\w.]+:(3478|443)\?transport=udp', u)][:1])]
                if not self.servers:
                    raise ValueError('the answer has none')
                self.until, self.trouble = time.monotonic() + LASTS / 2, ''
            except (OSError, ValueError, KeyError, TypeError) as error:  # an HTTP error says its number, and nothing of ours
                self.servers, self.until = [], time.monotonic() + 60
                self.failed(f'Cloudflare does not give one: {error}')
            return self.servers
