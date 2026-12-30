#!/usr/bin/env python3
"""Opens a program that was downloaded in Explorer, with a real Windows: Windows asks whether it may start, no starts nothing, yes starts it,
and the folder's window can be used after both.

    tests/x64/desktop/downloaded.py SESSION DIR     DIR/rootfs has Users/user/Downloads/opened.exe (tests/guest/src/opened.cpp)
"""
import asyncio
import base64
import io
import re
import sys
from pathlib import Path

from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'scripts'))
from desktop_picture import Session, rows_of  # noqa: E402

ENTER, ESCAPE, ALT, R = 13, 27, 18, 82
DISABLED = 0x08000000


async def main(name, where):
    log, failed = where / 'out/desktop.log', 0
    # As browsers mark what they save.
    (where / 'rootfs/Users/user/Downloads/opened.exe:Zone.Identifier').write_bytes(b'[ZoneTransfer]\r\nZoneId=3\r\nHostUrl=https://example.com/opened.exe\r\n')
    session = Session(name)
    await session.send('z 1280 800')

    async def follow():
        while await session.lines() is not None:
            pass

    async def key(code, *held):
        for k in held:
            await session.send(f'k {k} 1')
        await session.send(f'k {code} 1')
        await session.send(f'k {code} 0')
        for k in held:
            await session.send(f'k {k} 0')

    async def windows():
        """The visible top-level windows: (class, title, style)."""
        at = log.stat().st_size
        await session.send('d ')
        await asyncio.sleep(1)
        with log.open(errors='replace') as f:
            f.seek(at)
            found = [re.search(r"\[tree\] [0-9a-f]+ (.*?) '(.*)' -?\d+,-?\d+ .* style ([0-9a-f]+) ex [0-9a-f]+(.*)", line) for line in f]
        return [(m[1], m[2], int(m[3], 16)) for m in found if m and ' hidden' not in m[4]]

    async def comes(what, wanted, seconds=40):
        nonlocal failed
        for _ in range(seconds):
            now = await windows()
            if wanted(now):
                print(f'PASS  {what}', flush=True)
                return True
        failed = 1
        print(f'FAIL  {what}', *(f'        {w[0]} "{w[1]}" {w[2]:x}' for w in now), sep='\n', flush=True)
        await picture('failed')
        return False

    async def picture(what):
        with session.still():
            image = Image.frombytes('RGB', (session.width, session.height), b''.join(rows_of(session)))
        image.save(where / f'out/downloaded_{what}.png')
        small = io.BytesIO()
        image.save(small, 'JPEG', quality=60)
        text = base64.b64encode(small.getvalue()).decode()
        print(f'[picture downloaded_{what}]', *(text[i:i + 4000] for i in range(0, len(text), 4000)), f'[end of downloaded_{what}]', sep='\n', flush=True)

    def folder(now):
        return any(c == 'CabinetWClass' and t == 'Downloads' and not style & DISABLED for c, t, style in now)

    def asks(now):
        return any(c == '#32770' and 'Security Warning' in t for c, t, _ in now)

    def runs(now):
        return any(t == 'It has been opened' for _, t, _ in now)

    following = asyncio.ensure_future(follow())
    await session.send('r\texplorer.exe\t/select,C:\\Users\\user\\Downloads\\opened.exe')
    if await comes('the folder opens', folder):
        await asyncio.sleep(6)  # until the file is selected
        await key(ENTER)
        if await comes('Windows asks before a downloaded program starts', asks):
            await asyncio.sleep(1)
            await picture('asked')
            await key(ESCAPE)
            await comes('after a no the folder can be used, and the program does not run', lambda now: folder(now) and not asks(now) and not runs(now))
            await asyncio.sleep(1)
            await key(ENTER)
            if await comes('it asks again', asks):
                await asyncio.sleep(1)
                await key(R, ALT)
                await comes('after a yes the program runs, and the folder can be used', lambda now: folder(now) and not asks(now) and runs(now))
    for program in ('opened.exe', 'explorer.exe'):
        await session.send(f'r\ttaskkill.exe\t/f\t/im\t{program}')
    await asyncio.sleep(3)
    following.cancel()
    return failed


if __name__ == '__main__':
    sys.exit(asyncio.run(main(sys.argv[1], Path(sys.argv[2]))))
