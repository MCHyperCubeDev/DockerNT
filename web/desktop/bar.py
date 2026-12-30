"""What the page's taskbar and Start (web/ui/Taskbar.vue) know of Windows, and what they may do there. A part of gateway.py.

To the page, each as JSON that has one of these:
  {"windows": [[number, title, program, minimized], ...]}   all of them, in the order in which they came
  {"icon": [window, address]}
  {"picture": [window, address]}                            what it looks like now; no address: there is no picture
  {"programs": [{id, name, icon, target}, ...]}             what Start has
  {"pins": [id, ...], "tray": [[tip, address], ...], "unread": n}
  {"menu": 1}                                               the keyboard asked for Start
Which window is in front the session says itself: "w <number>".

From the page, the session's own lines (kernel/src/win32k/host.cpp): "O <window> <width> <height>", "x <window>", "U <what> <number>".
"""
import asyncio
import json
import re

from apps import file_of, icon_of, png, programs_in
from inside import inside

ALLOWED = re.compile(r'x \d{1,10}|O \d{1,10} \d{1,3} \d{1,3}|U (?:[2-9]|1[0-6]) \d{1,19}')
TELL_ALL = 'U 1 0'          # shell/taskbar.cpp: command
AGAIN = (0, 2, 6)           # seconds after which a window's icon is asked for: some set theirs late


def number_of(path):
    """What the shell calls a program (shell/programs.cpp)."""
    n = 2166136261
    for byte in re.sub('[A-Z]', lambda c: c[0].lower(), path).encode('utf-16-le', 'surrogatepass'):
        n = (n ^ byte) * 16777619 & 0xFFFFFFFF
    return n


def picture_of(width, height, pixels):
    """The fourth byte says how much is seen of what is behind; the colours are multiplied already."""
    raw = bytearray.fromhex(pixels)
    for i in range(3, len(raw), 4):
        if raw[i]:
            seen = raw[i] = 255 - raw[i]
            for n in range(i - 3, i):
                raw[n] = min(255, raw[n] * 255 // seen) if seen else 0
        else:
            raw[i] = 255
    return png(width, raw, height)


class Bar:
    last = {}               # by session: what Start had, for the next page until the shell has looked again

    def __init__(self, name, session, web):
        self.name, self.session, self.web = name, session, web
        self.windows = {}
        self.changed = False
        self.tasks = set()

    def soon(self, what):
        task = asyncio.ensure_future(what)
        self.tasks.add(task)
        task.add_done_callback(self.done)

    def done(self, task):
        self.tasks.discard(task)
        if not task.cancelled() and (e := task.exception()) and not isinstance(e, (OSError, RuntimeError)):  # the page has just gone
            print(f'the taskbar: {e!r}', flush=True)

    def stop(self):
        for task in self.tasks:
            task.cancel()

    async def say(self, **what):
        await self.web.send(json.dumps(what))

    async def icon(self, number):
        for wait in AGAIN:
            await asyncio.sleep(wait)
            if number not in self.windows:
                return
            await self.session.send(f'o {number}')

    async def read(self, how, *what):
        """In a thread: there is much to unpack."""
        try:
            now = await asyncio.get_running_loop().run_in_executor(None, how, *what)
        except (OSError, ValueError) as e:
            return print(f'the taskbar: {e}', flush=True)
        if 'programs' in now:
            Bar.last[self.name] = now
        await self.say(**now)

    @staticmethod
    def programs(file):
        return {'programs': [{'id': number_of(path), 'name': name, 'icon': icon, 'target': file_of(target)} for path, name, target, icon in programs_in(file)]}

    @staticmethod
    def shell(file):
        out = {'pins': [], 'tray': [], 'unread': 0}
        with inside(file, 'r', encoding='utf-8', errors='replace') as f:
            for line in f:
                kind, *rest = line.rstrip('\n').split('\t')
                if kind == 'pin':
                    out['pins'].append(number_of(rest[0]))
                elif kind == 'tray':
                    size, _, pixels = rest[1].partition(' ')
                    out['tray'].append([rest[0], png(int(size), bytes.fromhex(pixels)) if int(size) else ''])
                elif kind == 'unread':
                    out['unread'] = int(rest[0])
        return out

    async def told(self, line):
        """A line of the session."""
        kind, _, rest = line.partition(' ')
        if kind == 'l':
            numbers, program, title = (rest + '\t\t').split('\t')[:3]
            number, minimized = map(int, numbers.split())
            before, now = self.windows.get(number), (title, file_of(program), minimized)
            self.windows[number] = now
            self.changed = True
            if not before or before[0] != title:  # then the icon is often another one, too
                self.soon(self.icon(number))
        elif kind == '-':
            self.windows.pop(int(rest), None)
            self.changed = True
        elif kind == 'o':
            number, size, pixels = rest.split(' ')
            await self.say(icon=[int(number), icon_of(size, pixels)])
        elif kind == 'O':
            number, width, height, *pixels = rest.split()
            if pixels:
                address = await asyncio.get_running_loop().run_in_executor(None, picture_of, int(width), int(height), pixels[0])
            await self.say(picture=[int(number), address if pixels else ''])
        elif kind == 'h':  # the shell is there
            if self.name in Bar.last:
                await self.say(**Bar.last[self.name])
            await self.session.send(TELL_ALL)
        elif kind == 's':
            what, _, file = rest.partition(' ')
            if what == 'menu':
                await self.say(menu=1)
            elif what in ('programs', 'shell'):
                self.soon(self.read(getattr(self, what), file))

    async def flush(self):
        """After some lines: the windows, once for all of them."""
        if self.changed:
            self.changed = False
            await self.say(windows=[[n, *w] for n, w in self.windows.items()])
