"""What can be set on the page /settings (web/ui/Settings.vue). A part of gateway.py.

It is kept as JSON in the file WEBNT_SETTINGS, which scripts/run_desktop_x64.sh puts beside Windows; without that only until this ends:

  {"udp": false}               the desktop goes over TCP only (udp.py)
  {"gpu": false}               programs draw with the processor
  {"zone": "Asia/Shanghai"}    Windows' time zone, from its next start on

What the environment turns off, WEBNT_UDP=0 or WEBNT_GPU=0, stays off: that is said where dockerNT is started. So is whether it is public,
and with what password: the page only shows that. While it is public nothing can be set there, by whoever it is.

    web/desktop/settings.py FILE               the time zone in it, or nothing
"""
import json
import os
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
SWITCHES = {'udp': 'WEBNT_UDP', 'gpu': 'WEBNT_GPU'}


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
    return name in SWITCHES and isinstance(value, bool) or name == 'zone' and (value == '' or value in ZONES and zone_there(value))


class Settings:
    def __init__(self, env=os.environ):
        self.env, self.file = env, env.get('WEBNT_SETTINGS', '')
        self.values = read(self.file) if self.file else {}
        self.first = {name: env.get(of) for name, of in SWITCHES.items()}  # as this was started
        self.runs = self.zone          # what Windows was started with
        self.began = time.time()       # another one after a restart
        self.public = None             # seconds, when it is
        self.asks = True               # for the password
        self.apply()

    @property
    def zone(self):
        return self.values.get('zone', '')

    def fixed(self, name):
        return self.first[name] == '0'

    def apply(self):
        """Where these are used, the environment is asked (udp.py, gateway.py, apps.py)."""
        for name, of in SWITCHES.items():
            if self.values.get(name, True) and self.first[name] is None:
                self.env.pop(of, None)
            else:
                self.env[of] = self.first[name] if self.values.get(name, True) else '0'

    def told(self):
        return {'udp': self.env.get('WEBNT_UDP') != '0', 'gpu': self.env.get('WEBNT_GPU') != '0', 'fixed': [name for name in SWITCHES if self.fixed(name)],
                'zone': self.zone, 'zones': [z for z in ZONES if zone_there(z)], 'restart': self.zone != self.runs, 'began': self.began,
                'public': self.public, 'password': self.asks}

    def change(self, what):
        """Raises PermissionError or ValueError when it is not to be, and OSError when it cannot be kept."""
        if self.public is not None:
            raise PermissionError('public')
        if not isinstance(what, dict) or not what or not all(fits(name, value) for name, value in what.items()):
            raise ValueError('no such setting')
        if any(name in SWITCHES and self.fixed(name) for name in what):
            raise PermissionError('fixed')
        values = {**self.values, **what}
        if self.file:
            with open(self.file + '.new', 'w', encoding='utf-8') as f:
                json.dump(values, f)
            os.replace(self.file + '.new', self.file)
        self.values = values
        self.apply()


if __name__ == '__main__':
    print(read(sys.argv[1]).get('zone', ''))
