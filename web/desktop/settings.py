"""What can be set on the page /settings (web/ui/Settings.vue). A part of gateway.py.

It is kept as JSON in the file WEBNT_SETTINGS, which scripts/run_desktop_x64.sh puts beside Windows; without that only until this ends:

  {"udp": false}               the desktop goes over TCP only (udp.py)
  {"gpu": false}               programs draw with the processor
  {"commands": true}           an experiment: what programs draw goes to the browser as commands, where that is less (gateway.py)
  {"zone": "Asia/Shanghai"}    Windows' time zone, from its next start on

  {"public": true, "minutes": 5, "open": true}    who may come in, always all three: launch/public.py; open: without a password
  {"admin": {"salt": ..., "hash": ...}}           the password for this page, if it is not that of the desktop

What the environment turns off, WEBNT_UDP=0, WEBNT_GPU=0, WEBNT_COMMANDS=0 or WEBNT_PUBLIC=0, stays off. What else it says of these is only the beginning: what
is set here counts.

Who may come in is only changed with a password, and so is everything while visitors are there. It is that of the desktop, unless there is one
for this. Where visitors have been given that of the desktop there has to be one, or nothing can be changed.

    web/desktop/settings.py FILE zone          the time zone in it, or nothing
    web/desktop/settings.py FILE access        "1 5 0": public, the minutes, without a password; or nothing
"""
import contextlib
import hashlib
import hmac
import json
import os
import secrets
import sys
import time
import zoneinfo

# Of each that kernel/src/timezone.cpp knows the name of, one place, from west to east. Those of a day that is no longer kept are left out.
ZONES = '''Pacific/Honolulu America/Anchorage America/Los_Angeles America/Denver America/Phoenix America/Chicago America/Mexico_City America/New_York
America/Bogota America/Lima America/Halifax America/Caracas America/Santiago America/St_Johns America/Sao_Paulo America/Argentina/Buenos_Aires Atlantic/Azores Etc/UTC
Europe/London Africa/Casablanca Europe/Paris Europe/Berlin Europe/Warsaw Africa/Lagos Europe/Athens Africa/Cairo Africa/Johannesburg
Asia/Jerusalem Europe/Moscow Europe/Istanbul Asia/Riyadh Africa/Nairobi Asia/Tehran Asia/Dubai Asia/Kabul Asia/Karachi Asia/Tashkent Asia/Kolkata
Asia/Kathmandu Asia/Dhaka Asia/Yangon Asia/Bangkok Asia/Ho_Chi_Minh Asia/Jakarta Asia/Shanghai Asia/Hong_Kong Asia/Taipei Asia/Singapore Australia/Perth Asia/Tokyo Asia/Seoul
Australia/Adelaide Australia/Brisbane Australia/Sydney Pacific/Guam Asia/Vladivostok Pacific/Auckland Pacific/Fiji'''.split()
SWITCHES = {'udp': 'WEBNT_UDP', 'gpu': 'WEBNT_GPU', 'commands': 'WEBNT_COMMANDS'}
ACCESS = {'public', 'minutes', 'open'}
OFF = {'0', 'no', 'false', 'off'}      # as in launch/entry.sh


def zone_there(name):
    try:
        zoneinfo.ZoneInfo(name)
        return True
    except (ValueError, OSError, zoneinfo.ZoneInfoNotFoundError):
        return False


def read(file):
    """Programs on the desktop may reach the file, too: only what is known, and makes sense, is taken."""
    try:
        with open(file, encoding='utf-8') as f:
            had = json.load(f)
    except (OSError, ValueError):
        return {}
    if not isinstance(had, dict):
        return {}
    return {name: value for name, value in had.items() if fits(name, value)}


def fits(name, value):
    if name in SWITCHES or name in ('public', 'open'):
        return isinstance(value, bool)
    if name == 'minutes':
        return type(value) is int and 1 <= value <= 1440
    if name == 'admin':
        return isinstance(value, dict) and value.keys() == {'salt', 'hash'} and all(isinstance(v, str) for v in value.values())
    return name == 'zone' and (value == '' or value in ZONES and zone_there(value))


def hash_of(password, salt):
    return hashlib.scrypt(password.encode(), salt=salt.encode(), n=1 << 14, r=8, p=1).hex()


class Settings:
    def __init__(self, env=os.environ):
        self.env, self.file = env, env.get('WEBNT_SETTINGS', '')
        self.values = read(self.file) if self.file else {}
        self.first = {name: env.get(of) for name, of in SWITCHES.items()}  # as this was started
        self.runs = self.zone          # what Windows was started with
        self.began = time.time()       # another one after a restart
        self.public = None             # seconds, when it is
        self.asks = True               # for the password
        self.password = ''             # of the desktop
        self.held = env.get('WEBNT_PUBLIC', '').lower() in OFF
        self.apply()

    @property
    def zone(self):
        return self.values.get('zone', '')

    def fixed(self, name):
        return self.first[name] == '0'

    def on(self, name):
        """As it is set here, or else as this was started; commands are off unless they are asked for."""
        return not self.fixed(name) and self.values.get(name, name != 'commands' or self.first[name] == '1')

    def apply(self):
        """Where these are used, the environment is asked (udp.py, gateway.py, apps.py)."""
        for name, of in SWITCHES.items():
            if not self.on(name):
                self.env[of] = '0'
            elif name == 'commands':
                self.env[of] = '1'
            elif self.first[name] is None:
                self.env.pop(of, None)
            else:
                self.env[of] = self.first[name]

    def key(self):
        """Whose password it takes: that "own" to this, or that of the desktop, the "page"; or none does."""
        if 'admin' in self.values and not self.held:  # that is how one gets in again who has forgotten it
            return 'own'
        return 'page' if self.public is None or not self.asks else ''

    def opens(self, password):
        key = self.key()
        if not isinstance(password, str) or not key:
            return False
        if key == 'page':
            return hmac.compare_digest(password.encode(), self.password.encode())
        admin = self.values['admin']
        return hmac.compare_digest(hash_of(password, admin['salt']), admin['hash'])

    def told(self):
        return {**{name: self.on(name) for name in SWITCHES}, 'fixed': [name for name in SWITCHES if self.fixed(name)],
                'zone': self.zone, 'zones': [z for z in ZONES if zone_there(z)], 'restart': self.zone != self.runs, 'began': self.began,
                'public': self.public is not None, 'minutes': self.values.get('minutes') or max(1, round((self.public or 300) / 60)), 'open': not self.asks,
                'key': self.key(), 'held': self.held, 'admin': 'admin' in self.values}

    def needs_key(self, what=()):
        return self.public is not None or bool((ACCESS | {'admin'}) & set(what))

    def change(self, what):
        """Whether all has to start again for it. Who asks has given the password if it needs one. Raises PermissionError or ValueError when
        it is not to be, and OSError when it cannot be kept."""
        if not isinstance(what, dict) or not what:
            raise ValueError('no such setting')
        what = dict(what)
        if 'admin' in what:
            password = what['admin']
            if not isinstance(password, str) or not 8 <= len(password) <= 128 or password == self.password:
                raise ValueError('admin')
            salt = secrets.token_hex(16)
            what['admin'] = {'salt': salt, 'hash': hash_of(password, salt)}
        if not all(fits(name, value) for name, value in what.items()) or ACCESS & what.keys() and not ACCESS <= what.keys():
            raise ValueError('no such setting')
        if what.get('public'):
            if self.held:
                raise PermissionError('fixed')
            if not what['open'] and 'admin' not in {**self.values, **what}:
                raise ValueError('admin')
            if self.file and not self.links():
                raise ValueError('links')
        if any(name in SWITCHES and self.fixed(name) for name in what):
            raise PermissionError('fixed')
        values = {**self.values, **what}
        if self.file:
            with open(self.file + '.new', 'w', encoding='utf-8') as f:
                json.dump(values, f)
            os.replace(self.file + '.new', self.file)
        self.values = values
        self.apply()
        if 'public' not in what:
            return False
        now = (True, self.public / 60, not self.asks) if self.public is not None else (False,)
        return now != ((True, what['minutes'], what['open']) if what['public'] else (False,))

    def links(self):
        """Whether files can have two names there, without which it cannot be public."""
        one, two = self.file + '.link', self.file + '.link2'
        try:
            with open(one, 'w'):
                os.link(one, two)
            return True
        except OSError:
            return False
        finally:
            for name in (one, two):
                with contextlib.suppress(OSError):
                    os.unlink(name)


if __name__ == '__main__':
    had = read(sys.argv[1])
    if sys.argv[2] == 'zone':
        print(had.get('zone', ''))
    elif ACCESS <= had.keys():
        print(int(had['public']), had['minutes'], int(had['open']))
