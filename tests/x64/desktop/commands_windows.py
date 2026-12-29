#!/usr/bin/env python3
"""What drawing commands save, with real Windows programs: the same pictures are packed twice, with them and without.

    tests/x64/desktop/commands_windows.py SESSION [FOLDER]

With FOLDER there is a picture of each program after its steps: green is what the browser has drawn from commands, grey what came as a picture.

Nothing else may be looking at the session. The programs are closed again. Fails when commands save nothing at all."""
import asyncio
import os
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'web/desktop'))
from gateway import Pictures, Session  # noqa: E402

W, H = 1280, 800
WORDS = 'The quick brown fox jumps over the lazy dog and runs on.'
DOWN, PAGE_UP, PAGE_DOWN = 40, 33, 34


def key(code):
    return f'k {code} 1', f'k {code} 0'


NOTEPAD = [('typing', [f't {c}' for c in WORDS]), ('40 lines', [x for n in range(40) for x in (f't {n} {WORDS}', *key(13))]),
           ('page up and down', [x for _ in range(3) for x in (*key(PAGE_UP), *key(PAGE_DOWN))])]
LIST = [('down', [x for _ in range(12) for x in key(DOWN)]), ('page up and down', [x for _ in range(3) for x in (*key(PAGE_DOWN), *key(PAGE_UP))]),
        ('the wheel', [x for _ in range(6) for x in ('w -120',)])]
PROGRAMS = [('notepad.exe', '', NOTEPAD), ('explorer.exe', 'C:\\Windows\\System32', LIST), ('regedit.exe', '', LIST), ('taskmgr.exe', '', LIST),
            ('charmap.exe', '', LIST), ('cmd.exe', '/k dir C:\\Windows\\System32', [('dir', ['t dir /w', *key(13)])])]


folder = Path(sys.argv[2]) if len(sys.argv) > 2 else None
if folder:
    from commands_shown import Shown, show  # beside this


class Packers:
    def __init__(self, session):
        self.session, self.dirty, self.bytes, self.said = session, None, [0, 0], 0
        self.news, self.shown = asyncio.Event(), None

    async def start(self):
        self.both = [await Pictures.start(), await Pictures.start()]
        if not all(self.both):
            raise SystemExit('there is no pntpicture')

    def time(self):
        """Of the processor, in ms."""
        ticks = [open(f'/proc/{p.process.pid}/stat').read().rpartition(')')[2].split()[11:13] for p in self.both]
        return [sum(map(int, t)) * 1000 // os.sysconf('SC_CLK_TCK') for t in ticks]

    async def follow(self):
        while (lines := await self.session.lines()) is not None:
            for line in lines:
                if line.startswith('f '):
                    self.dirty = (0, 0, self.session.width, self.session.height)
                elif line.startswith('d '):
                    x, y, w, h = map(int, line.split()[1:])
                    l, t, r, b = self.dirty or (x, y, x + w, y + h)
                    self.dirty = min(l, x), min(t, y), max(r, x + w), max(b, y + h)
                else:
                    continue
                self.news.set()

    async def pack(self):
        while True:
            await self.news.wait()
            self.news.clear()
            await asyncio.sleep(1 / 30)
            if not self.dirty or not self.session.memory:
                continue
            (l, t, r, b), self.dirty = self.dirty, None
            size = self.session.width, self.session.height
            r, b = min(r, size[0]), min(b, size[1])
            copied = self.session.copy(l, t, r - l, b - t)
            if not copied:
                continue
            pixels, _, drawn = copied
            self.said += len(drawn or b'')
            for i, packer in enumerate(self.both):
                data = await packer.picture(pixels, l, t, r - l, b - t, *size, 0, (drawn or b'') if i else b'')
                self.bytes[i] += len(data)
                if i and folder:
                    if not self.shown or (self.shown.width, self.shown.height) != size:
                        self.shown = Shown(*size)
                    self.shown.take(data)
                if i and (drawn is None or packer.anew):
                    await self.session.send('C')


async def main():
    session = Session(sys.argv[1])
    packers = Packers(session)
    await packers.start()
    for line in (f'z {W} {H} 96', 'C'):
        await session.send(line)
    tasks = [asyncio.ensure_future(f()) for f in (packers.follow, packers.pack)]
    totals = [0, 0]

    async def measure(name, lines, wait):
        before, said, busy = list(packers.bytes), packers.said, packers.time()
        for line in lines:
            await session.send(line)
            await asyncio.sleep(0.05)
        await asyncio.sleep(wait)
        now = [b - a for a, b in zip(before, packers.bytes)]
        for i in (0, 1):
            totals[i] += now[i]
        ms = [b - a for a, b in zip(busy, packers.time())]
        print(f'{name:42} {now[0] / 1024:9.1f} KB {now[1] / 1024:9.1f} KB  {100 * now[1] / max(1, now[0]):4.0f} %   {ms[0]:5} ms {ms[1]:5} ms   {(packers.said - said) / 1024:8.1f} KB said',
              flush=True)

    began = time.monotonic()
    print(f'{"":42} {"pixels":>12} {"commands":>12}          packing: without, with')
    await measure('the desktop', [], 5)
    for program, more, steps in PROGRAMS:
        await measure(program, ['\t'.join(['r', program, *more.split()])], 7)
        await session.send(f'm {W // 2} {H // 2} 0')
        for name, lines in steps:
            await measure(f'{program}: {name}', lines, 1)
        if folder and packers.shown:
            name = f'commands_{program[:-4]}'
            show(packers.shown.picture(session.copy(0, 0, session.width, session.height)[0]), folder / f'{name}.png', name)
        await session.send('\t'.join(['r', 'taskkill.exe', '/f', '/im', program]) if program != 'explorer.exe' else 'k 18 1\nk 115 1\nk 115 0\nk 18 0')
        await asyncio.sleep(1.5)
    print(f'{"all":42} {totals[0] / 1024:9.1f} KB {totals[1] / 1024:9.1f} KB  {100 * totals[1] / max(1, totals[0]):4.0f} %   in {time.monotonic() - began:.0f} s')
    if any(t.done() for t in tasks):
        for t in tasks:
            if t.done():
                t.result()
        raise SystemExit('the session has ended')
    if totals[1] >= totals[0]:
        raise SystemExit('commands save nothing')
    for t in tasks:
        t.cancel()
    for p in packers.both:
        p.close()


asyncio.run(main())
