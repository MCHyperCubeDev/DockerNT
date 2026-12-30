"""Each program in a tab of the browser, without a desktop: the other half of gateway.py.

/apps lists the programs of the Start menu and the windows that are open. /app/start/<id> starts one of them and shows its window,
/app/<window> shows one that is there. The kernel can show single windows apart from the desktop (kernel/src/win32k/view.cpp), with their
menus and dialogs. The desktop itself then has a connection that nobody looks at: it says which windows there are.

There is either the desktop or the tabs: whoever opens one ends the other. The windows stay as they are.

To the page /apps, as JSON: {"programs": [{id, name, icon}]}, once they are known, {"windows": [{id, title, icon, open}]} and {"wallpaper":
address}, the picture of the desktop or "" for none, each again whenever it changes. From it: "close <window>".

To a tab, besides the lines of the desktop's page (gateway.py): "A <window>" what it shows from now on, "T <title>", "I <address of the
icon>", "N <window> <title>" for a new window that should get a tab, "m" when the window was minimized, "E" when it has gone, "P" when
the program takes long to show one and "U" when there is no such program. From it: "H 0" and "H 1", whether it is hidden or seen.
"""
import asyncio
import base64
import contextlib
import hashlib
import json
import os
import struct
import time
import zlib

from inside import inside

SLOW = 12           # seconds until somebody who waits for a window is told that this takes long
SETTLED = 0.6       # seconds that a window has to be there before it gets a tab: some programs show a picture first
ICONS = (192, 512)  # the sizes that browsers want for something that is installed
SOON = 15           # seconds in which a program may put another window where its first one was


def png(size, pixels, height=0):
    """The address of a picture made of BGRA. It is as high as wide if nothing else is said."""
    height = height or size
    rows = bytearray()
    for y in range(height):
        row = bytearray(pixels[y * size * 4:(y + 1) * size * 4])
        row[0::4], row[2::4] = row[2::4], row[0::4]
        rows += b'\0' + row

    def part(kind, data):
        return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))
    data = b'\x89PNG\r\n\x1a\n' + part(b'IHDR', struct.pack('>2I5B', size, height, 8, 6, 0, 0, 0)) + part(b'IDAT', zlib.compress(rows)) + part(b'IEND', b'')
    return 'data:image/png;base64,' + base64.b64encode(data).decode()


def icon_of(size, pixels):
    """As the session sends an icon: a number of eight digits for each pixel."""
    return png(int(size), b''.join(bytes.fromhex(pixels[i:i + 8])[::-1] for i in range(0, len(pixels), 8)))


def programs_in(file):
    """What pntshell.exe has written (shell/programs.cpp): path, name, the program that it opens, icon."""
    with inside(file, 'r', encoding='utf-8', errors='replace') as f:
        for line in f:
            path, name, target, icon = line.rstrip('\n').split('\t')
            size, _, pixels = icon.partition(' ')
            yield path, name, target, png(int(size), bytes.fromhex(pixels)) if int(size) else ''


def large_icon(file):
    """What pntshell.exe has written of one program: its path, and the size and BGRA of its icon. That is 256 pixels wide, but many
    programs only have one of 48, which is in the corner then."""
    with inside(file, 'r', encoding='utf-8', errors='replace') as f:
        path, _, icon = f.read().partition('\t')
    size, _, pixels = icon.strip().partition(' ')
    size, data = int(size or 0), bytes.fromhex(pixels)
    rows = [data[y * size * 4:(y + 1) * size * 4] for y in range(size)]
    for small in 32, 48, 64, 128:
        if small < size and not any(any(r[small * 4:]) for r in rows[:small]) and not any(any(r) for r in rows[small:]):
            return path, small, b''.join(r[:small * 4] for r in rows[:small])
    return path, size, data


def resized(size, pixels, to):
    """BGRA of another size, with what is between two pixels in between."""
    at = [(min(int(p), size - 1), min(int(p) + 1, size - 1), p - int(p)) for p in (max(0, (i + 0.5) * size / to - 0.5) for i in range(to))]
    wide = []
    for y in range(size):
        r = pixels[y * size * 4:(y + 1) * size * 4]
        s = [v if i & 3 == 3 else v * r[i | 3] / 255 for i, v in enumerate(r)]  # a colour counts as much as it is seen
        wide.append([s[a * 4 + c] * (1 - f) + s[b * 4 + c] * f for a, b, f in at for c in range(4)])
    out = bytearray()
    for a, b, f in at:
        row = [p * (1 - f) + q * f for p, q in zip(wide[a], wide[b])]
        for i in range(0, to * 4, 4):
            alpha = row[i + 3]
            out += bytes((*(min(255, round(v * 255 / alpha)) if alpha else 0 for v in row[i:i + 3]), round(alpha)))
    return bytes(out)


def file_of(path):
    return path.rpartition('\\')[2].lower()


class Tab:
    def __init__(self, web):
        self.web, self.task = web, asyncio.current_task()
        self.window = 0         # which it shows
        self.program = None     # the id of the program that was started for it
        self.hidden = self.listens = False
        self.draws = None       # whether the programs can draw with its GPU; None until it has said so
        self.said = asyncio.Event()  # it has
        self.used = 0.0         # when the user last did something there


class Apps:
    def __init__(self, gateway, session, gpus):
        self.gateway, self.connect, self.drawers = gateway, session, gpus  # the classes of gateway.py, which imports this
        self.starting = asyncio.Lock()
        self.changing = asyncio.Lock()  # what the programs draw with
        self.clear()

    def clear(self):
        self.session = None     # the desktop's, which nobody looks at
        self.tasks = []
        self.gpus = None
        self.gpu_there = False  # a tab has one
        self.hosts = {}         # by the number of what draws: the tab that does it, for all the tabs that show something of it
        self.programs = {}      # by id: path, name, target, icon
        self.known = asyncio.Event()  # the programs are
        self.large = {}         # by the path of a program: a future for the size and pixels of its large icon
        self.files = {}         # by path and size: the PNG made of that
        self.wallpaper = None   # its address, once it is known
        self.windows = {}       # by number: program, title, icon
        self.complete = False   # those that were there before have all been told
        self.tabs = set()
        self.lists = set()      # the connections of the pages with the list
        self.waiting = []       # who has started a program: the file it opens, and a future for its window
        self.answered = asyncio.Event()  # an icon has come

    # ---- the desktop that nobody looks at ----

    async def enter(self):
        """Makes the session one of tabs. False when there is no session."""
        async with self.starting:
            if self.session:
                return True
            if viewer := self.gateway.viewer:
                viewer.cancel()
                await asyncio.wait([viewer], timeout=5)
            try:
                self.session = self.connect(self.gateway.name)
                await self.session.send('z 0 0')
                await self.session.send('r\tpntshell.exe\tlist')
                await self.session.send('r\tpntshell.exe\twallpaper')  # stays, and tells of each new one
            except OSError:
                self.session = None
                return False
            await self.draw_with(False)  # programs that the browser has drawn for are told that it no longer does
            self.tasks = [asyncio.ensure_future(self.listen()), asyncio.ensure_future(self.icons())]
            return True

    # ---- the GPU ----
    # What a program draws with it has to stay in one page. That tab gives the others their pictures (gpu.js, app.js).

    async def draw_with(self, able):
        if self.gpus:
            self.gpus.stop()
        self.gpu_there, session = able, self.session
        self.gpus = self.gateway.gpus = gpus = self.drawers(self.host, lambda: session.send('G'))
        await gpus.start(self.gateway.name, able)
        await session.send('G')

    async def can_draw(self, tab, able):
        tab.draws = able and os.environ.get('WEBNT_GPU') != '0'
        await self.look_for_gpu()
        tab.said.set()

    async def look_for_gpu(self):
        async with self.changing:
            able = any(t.draws for t in self.tabs)
            if self.session and able != self.gpu_there:
                with contextlib.suppress(OSError):
                    await self.draw_with(able)

    async def host(self, line):
        """A program begins to draw: the tab does it that the user is in."""
        able = [t for t in self.tabs if t.draws]
        if able:
            tab = max(able, key=lambda t: (not t.hidden, t.used))
            self.hosts[line.split()[1]] = tab
            await self.say(tab, line)

    async def leave(self):
        """Ends all of it: for the desktop."""
        async with self.starting:
            if not self.session:
                return
            session, gpus, tasks, others = self.session, self.gpus, self.tasks, [t.task for t in self.tabs] + [t.task for t in self.lists]
            self.clear()
            for t in tasks + others:
                t.cancel()
            await asyncio.wait(tasks + others, timeout=5)
            gpus.stop()
            session.close()

    async def listen(self):
        session = self.session
        while (lines := await session.lines()) is not None:
            for line in lines:
                kind, _, rest = line.partition(' ')
                if kind == 'l':
                    numbers, program, title = (rest + '\t\t').split('\t')[:3]
                    self.window(int(numbers.split()[0]), program, title)
                elif kind == '-':
                    self.windows.pop(int(rest), None)
                    await self.tell()
                elif kind == 'k':  # a picture of a program that draws with the GPU
                    if tab := self.hosts.get(rest.partition(' ')[0]):
                        await self.say(tab, line)
                elif kind == 'n' and not self.complete:  # after the first list of windows
                    self.complete = True
                elif kind == 'o':
                    number, size, pixels = rest.split(' ')
                    if window := self.windows.get(int(number)):
                        window['icon'] = icon_of(size, pixels)
                        await self.tell()
                        for tab in self.tabs:
                            if tab.window == int(number):
                                await self.say(tab, 'I ' + window['icon'])
                    self.answered.set()
                elif kind == 's' and rest.startswith('programs '):
                    await self.found(rest.partition(' ')[2])
                elif kind == 's' and rest.startswith('icon '):
                    await self.drawn(rest.partition(' ')[2])
                elif kind == 's' and rest.startswith('wallpaper '):
                    await self.papered(rest.partition(' ')[2])
                elif kind == 'p' and self.tabs and self.complete:
                    await self.say(max(self.tabs, key=lambda t: t.used), line)
            await self.tell()
        # Windows has ended: the tabs hear of it themselves.
        for one in list(self.lists):
            await self.say(one, json.dumps({'ended': True}))
        self.session.close()
        self.gpus.stop()
        self.tasks[1].cancel()
        self.clear()

    def window(self, number, program, title):
        new = number not in self.windows
        window = self.windows.setdefault(number, {'icon': '', 'asked': 0, 'since': time.monotonic()})
        window.update(program=program, title=title)
        if new:
            if self.complete:
                file = file_of(program)
                # Somebody waits for just this program, or else for one that opens something with another.
                claim = next((w for w in self.waiting if w[0] == file), None) or next(iter(self.waiting), None)
                if claim:
                    self.waiting.remove(claim)
                    if not claim[1].done():
                        claim[1].set_result(number)
                        return
                asyncio.ensure_future(self.offer(number))
        else:
            window['asked'] = min(window['asked'], 2)  # with another title the icon is often another one, too
            for tab in self.tabs:
                if tab.window == number:
                    asyncio.ensure_future(self.say(tab, 'T ' + title))

    async def offer(self, number):
        """A program has opened a window by itself: the tab that the user is in opens one for it, if the browser lets it."""
        await asyncio.sleep(SETTLED)
        window = self.windows.get(number)
        if window and self.tabs and not any(t.window == number for t in self.tabs):
            await self.say(max(self.tabs, key=lambda t: t.used), f'N {number} {window["title"]}')

    async def icons(self):
        """Asks for them, one after the other. A window may get its own only after a while."""
        while True:
            await asyncio.sleep(0.3)
            for number, window in list(self.windows.items()):
                if window['asked'] >= 3 or time.monotonic() < window.get('again', 0):
                    continue
                window['asked'] += 1
                window['again'] = time.monotonic() + 2
                self.answered.clear()
                await self.session.send(f'o {number}')
                with contextlib.suppress(asyncio.TimeoutError):
                    await asyncio.wait_for(self.answered.wait(), 1)

    async def found(self, file):
        def read():
            return {hashlib.sha256(path.lower().encode()).hexdigest()[:12]: {'path': path, 'name': name, 'target': file_of(target), 'icon': icon}
                    for path, name, target, icon in programs_in(file)}
        try:
            self.programs = await asyncio.get_running_loop().run_in_executor(None, read)
        except (OSError, ValueError) as e:
            return print(f'the list of programs: {e}', flush=True)
        self.known.set()
        for one in list(self.lists):
            await self.say(one, self.programs_told())

    # ---- programs that are installed ----
    # The browser can make an app of the list, and of each program: it gets a window of its own then, a name and an icon.

    def manifest(self, path, sign):
        if path == '/apps.webmanifest':
            name, start, icons = 'dockerNT', '/apps', [f'/apps-{size}.png' for size in ICONS]
        else:
            id = path[5:-12]
            if id not in self.programs:
                return None
            name, start, icons = self.programs[id]['name'], f'/app/start/{id}', [f'/app/icon/{id}-{sign(id)}-{size}.png' for size in ICONS]
        # A tab soon has another address than the one that starts the program, so all of /app... is inside.
        return json.dumps({'id': start, 'name': name, 'short_name': name, 'start_url': start, 'scope': '/app', 'display': 'standalone',
                           'theme_color': '#f3f3f3', 'background_color': '#f3f3f3',
                           'icons': [{'src': i, 'sizes': f'{size}x{size}', 'type': 'image/png'} for i, size in zip(icons, ICONS)]}).encode()

    async def icon_file(self, id, size):
        if id not in self.programs or not self.session or size not in ICONS:
            return None
        path = self.programs[id]['path']
        if path not in self.large:
            self.large[path] = asyncio.get_running_loop().create_future()
            await self.session.send(f'r\tpntshell.exe\ticon\t{path}')
        try:
            has, pixels = await asyncio.wait_for(asyncio.shield(self.large[path]), 15)
        except asyncio.TimeoutError:
            self.large.pop(path, None)
            return None
        if has and (path, size) not in self.files:
            address = await asyncio.get_running_loop().run_in_executor(None, lambda: png(size, resized(has, pixels, size)))
            self.files[path, size] = base64.b64decode(address.partition(',')[2])
        return self.files.get((path, size))

    async def drawn(self, file):
        try:
            path, size, pixels = await asyncio.get_running_loop().run_in_executor(None, large_icon, file)
        except (OSError, ValueError) as e:
            return print(f'the icon of a program: {e}', flush=True)
        if path in self.large and not self.large[path].done():
            self.large[path].set_result((size, pixels))

    def program_of(self, window):
        """The id of the program in the Start menu that a window is of, if there is one."""
        file = window and file_of(window['program'])
        return next((id for id, p in self.programs.items() if file and p['target'] == file), None)

    async def papered(self, file):
        def read():
            with inside(file) as f:
                return f.read()
        try:
            data = await asyncio.get_running_loop().run_in_executor(None, read)
        except OSError as e:
            return print(f'the wallpaper: {e}', flush=True)
        now = 'data:image/jpeg;base64,' + base64.b64encode(data).decode() if data else ''
        if now != self.wallpaper:
            self.wallpaper = now
            for one in list(self.lists):
                await self.say(one, json.dumps({'wallpaper': now}))

    # ---- the pages ----

    @staticmethod
    async def say(to, line):
        with contextlib.suppress(OSError, RuntimeError):  # it has just gone
            await to.web.send(line)

    def programs_told(self):
        return json.dumps({'programs': [{'id': id, 'name': p['name'], 'icon': p['icon']} for id, p in self.programs.items()]})

    async def tell(self):
        """The windows, to the pages with the list."""
        shown = {t.window for t in self.tabs}
        now = json.dumps({'windows': [{'id': n, 'title': w['title'], 'icon': self.icon(w), 'open': n in shown} for n, w in self.windows.items()]})
        for one in list(self.lists):
            if one.window != now:
                one.window = now
                await self.say(one, now)

    def icon(self, window):
        return window['icon'] or next((p['icon'] for p in self.programs.values() if p['target'] == file_of(window['program'])), '')

    def loud(self, tab):
        """Whether programs are heard in this tab: only one plays, that which was used last."""
        return tab is max((t for t in self.tabs if t.listens), key=lambda t: t.used, default=None)

    async def serve(self, web, path):
        if not await self.enter():
            return await web.send('{"ended": true}' if path == '/apps/session' else 'x 0')
        tab = Tab(web)
        try:
            if path == '/apps/session':
                return await self.list(tab)
            number = await self.start(tab, path.split('/')[3]) if path.startswith('/app/start/') else int(path.split('/')[2])
            if number is not None:
                await self.show(tab, number)
        except ValueError:
            await web.send('E')
        except asyncio.CancelledError:
            await self.say(tab, 'taken' if path != '/apps/session' else '{"taken": true}')
        finally:
            self.tabs.discard(tab)
            self.lists.discard(tab)
            self.hosts = {n: t for n, t in self.hosts.items() if t is not tab}
            await self.look_for_gpu()
            await self.tell()

    async def list(self, one):
        self.lists.add(one)
        one.window = None  # what it was told last
        if self.known.is_set():
            await self.say(one, self.programs_told())
        await self.tell()
        if self.wallpaper:
            await self.say(one, json.dumps({'wallpaper': self.wallpaper}))
        while (text := await one.web.receive()) is not None:
            what, _, number = text.partition(' ')
            if what == 'close' and number.isdigit() and self.session:
                await self.session.send(f'x {number}')

    async def start(self, tab, id):
        """Starts a program for a tab. The number of its window."""
        self.tabs.add(tab)
        tab.used = time.monotonic()
        with contextlib.suppress(asyncio.TimeoutError):
            await asyncio.wait_for(self.known.wait(), 60)
        if id not in self.programs:
            return await tab.web.send('U')
        program = self.programs[id]
        tab.program = id
        await self.say(tab, 'T ' + program['name'])
        if program['icon']:
            await self.say(tab, 'I ' + program['icon'])
        claim = program['target'], asyncio.get_running_loop().create_future()
        self.waiting.append(claim)
        gone = asyncio.ensure_future(self.gone(tab))
        try:
            with contextlib.suppress(asyncio.TimeoutError):  # a program looks only when it starts whether there is a GPU
                await asyncio.wait_for(tab.said.wait(), 5)
            await self.session.send(f'r\tpntshell.exe\tlaunch\t{program["path"]}')
            done, _ = await asyncio.wait([claim[1], gone], timeout=SLOW, return_when=asyncio.FIRST_COMPLETED)
            if not done:
                await self.say(tab, 'P')
                done, _ = await asyncio.wait([claim[1], gone], return_when=asyncio.FIRST_COMPLETED)
            if claim[1] not in done:
                return None
            return claim[1].result()
        finally:
            gone.cancel()
            await asyncio.wait([gone])
            if claim in self.waiting:
                self.waiting.remove(claim)

    async def gone(self, tab):
        """Returns when the browser has closed the connection. What else it says before there is a window is of no use."""
        with contextlib.suppress(OSError, asyncio.IncompleteReadError):
            while (text := await tab.web.receive()) is not None:
                if text in ('g', 'g 0'):
                    await self.can_draw(tab, text == 'g')

    async def show(self, tab, number):
        began = time.monotonic()
        while True:
            window = self.windows.get(number)
            if self.complete and not window:
                return await tab.web.send('E')
            for other in list(self.tabs):
                if other is not tab and other.window == number:
                    other.task.cancel()
                    await asyncio.wait([other.task], timeout=5)
            tab.window = number
            self.tabs.add(tab)
            await tab.web.send(f'A {number}')
            if window:
                await tab.web.send('T ' + window['title'])
                if icon := self.icon(window):
                    await tab.web.send('I ' + icon)
            if program := tab.program or self.program_of(window):
                await tab.web.send('Y ' + program)
            await self.tell()
            if not await self.gateway.show(tab.web, tab):
                return
            # The window has gone. Some programs first show one that says that they start: then a newer one is meant.
            program, before, number = window and window['program'], window and window['since'], None
            if program and time.monotonic() - began < SOON:
                for _ in range(20):
                    await asyncio.sleep(0.1)
                    shown = {t.window for t in self.tabs}
                    number = next((n for n, w in self.windows.items() if w['program'] == program and w['since'] > before and n not in shown), None)
                    if number:
                        break
            if not number:
                return await tab.web.send('E')
