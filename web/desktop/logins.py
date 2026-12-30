"""Who has logged in, for the administrator's page of the settings. A part of gateway.py.

It is kept in logins.json, beside the file of settings.py, for 90 days, and LEFT entries of each kind at most. The page gets it only with the
password that changes the settings. One entry is for one address and one browser:

  {"how": "page", "ip": "...", "agent": "...", "first": 0, "last": 0, "count": 1, "sure": true, "way": "..."}

  how     the password: "page", the desktop's; "own", the administrator's; "wrong", neither. "open": none was asked for;
          "kept": it was logged in already when it came
  count   how often the password was given
  sure    whether the address is what a proxy has seen, and not only what the browser may have said itself
  way     all that was said of the address

Where an address is comes from the files of ip2region (scripts/fetch_regions.sh) in the folder regions, if they are there. Nobody is asked.
"""
import contextlib
import ipaddress
import json
import os
import struct
import time
from pathlib import Path

LEFT = {'own': 100, 'page': 100, 'open': 100, 'kept': 50, 'wrong': 50}
DAYS = 90
REGIONS = Path(__file__).with_name('regions')
# Of Cloudflare's own computers, which many platforms have in front: https://www.cloudflare.com/ips/
CLOUDFLARE = [ipaddress.ip_network(n) for n in '''173.245.48.0/20 103.21.244.0/22 103.22.200.0/22 103.31.4.0/22 141.101.64.0/18 108.162.192.0/18
190.93.240.0/20 188.114.96.0/20 197.234.240.0/22 198.41.128.0/17 162.158.0.0/15 104.16.0.0/13 104.24.0.0/14 172.64.0.0/13 131.0.72.0/22
2400:cb00::/32 2606:4700::/32 2803:f800::/32 2405:b500::/32 2405:8100::/32 2a06:98c0::/29 2c0f:f248::/32'''.split()]


def address(text):
    try:
        ip = ipaddress.ip_address(text.strip().strip('[]'))
    except ValueError:
        return None
    return getattr(ip, 'ipv4_mapped', None) or ip


def visitor(peer, headers):
    """The visitor's address, and whether a proxy has seen it. Each proxy adds whom it has seen at the end of X-Forwarded-For, and what is before that
    the browser may have written itself. So it is read from the end, past what is near and Cloudflare."""
    said, cloud = [*headers.get('x-forwarded-for', '').split(','), peer], False
    near = None
    for text in reversed(said):
        ip = address(text)
        if ip is None:
            break
        if any(ip in net for net in CLOUDFLARE):
            cloud = True
            if real := address(headers.get('cf-connecting-ip', '')):
                return str(real), True
        elif ip.is_global:
            return str(ip), True
        near = ip
    for name in ('cf-connecting-ip', 'x-real-ip'):
        ip = address(headers.get(name, ''))
        if ip and ip.is_global:
            return str(ip), False
    return str(near or peer), not cloud


def region(text):
    """["中国", "广东省", "深圳市", "电信", "CN"], what is not known is empty; or none. The files are sorted: xdb, version 3."""
    ip = address(text)
    if not ip or not ip.is_global:
        return None
    key, n = ip.packed, len(ip.packed)
    try:
        with open(REGIONS / f'ip2region_v{ip.version}.xdb', 'rb') as f:
            f.seek(256 + (key[0] * 256 + key[1]) * 8)
            start, end = struct.unpack('<II', f.read(8))
            size = 2 * n + 6
            low, high = 0, (end - start) // size
            while low <= high:
                middle = (low + high) // 2
                f.seek(start + middle * size)
                entry = f.read(size)
                first, last = entry[:n], entry[n:2 * n]
                if n == 4:
                    first, last = first[::-1], last[::-1]
                if key < first:
                    high = middle - 1
                elif key > last:
                    low = middle + 1
                else:
                    length, at = struct.unpack('<HI', entry[2 * n:])
                    f.seek(at)
                    parts = f.read(length).decode().split('|')
                    return ['' if p == '0' else p for p in parts] if len(parts) == 5 and parts[0] != '0' else None
    except (OSError, ValueError, struct.error):
        pass
    return None


def fits(e):
    return isinstance(e, dict) and e.get('how') in LEFT and all(isinstance(e.get(k), str) for k in ('ip', 'agent', 'way')) \
        and all(type(e.get(k)) is int for k in ('first', 'last', 'count')) and isinstance(e.get('sure'), bool)


class Logins:
    def __init__(self, settings):
        self.file = os.path.join(os.path.dirname(settings), 'logins.json') if settings else ''
        self.all = []  # the last one first
        with contextlib.suppress(OSError, ValueError):
            if self.file:
                with open(self.file, encoding='utf-8') as f:
                    self.all = [e for e in json.load(f) if fits(e)]

    def note(self, how, writer, headers):
        """How: as above, or "open" or "kept" for one that has only opened a page, which is nothing new after its login."""
        peer = (writer.get_extra_info('peername') or ('',))[0]
        ip, sure = visitor(peer, headers)
        agent, now = headers.get('user-agent', '')[:300], int(time.time())
        came = how in ('open', 'kept')
        entry = next((e for e in self.all if e['ip'] == ip and e['agent'] == agent and (e['how'] != 'wrong' if came else e['how'] == how)), None)
        if entry and came and now - entry['last'] < 60:
            return
        if entry:
            self.all.remove(entry)
        else:
            entry = {'how': how, 'ip': ip, 'agent': agent, 'first': now, 'count': 0}
        entry.update(last=now, count=entry['count'] + (not came), sure=sure, way=', '.join(filter(None, [headers.get('x-forwarded-for', ''), peer]))[:300])
        left, kept = dict(LEFT), []
        for e in [entry, *self.all]:
            if left[e['how']] and now - e['last'] < DAYS * 86400:
                left[e['how']] -= 1
                kept.append(e)
        self.all = kept
        if self.file:
            with contextlib.suppress(OSError):  # without room for it one can still log in
                with open(os.open(self.file + '.new', os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600), 'w', encoding='utf-8') as f:
                    json.dump(self.all, f, ensure_ascii=False)
                os.replace(self.file + '.new', self.file)

    def told(self):
        return [{**e, 'region': region(e['ip']), 'near': not (address(e['ip']) or ipaddress.ip_address('8.8.8.8')).is_global} for e in self.all]
