#!/usr/bin/env python3
"""Puts fingers on the windows of C:\\t\\touch.exe (tests/guest/src/touch.cpp) in a running session, and prints what those heard.
    touch.py SESSION ROOTFS"""
import asyncio
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'web/desktop'))
from gateway import Session  # noqa: E402

out = Path(sys.argv[2]) / 't/touch.txt'
now = 1000  # the screen's clock: what the test waits for does not count


async def main():
    session = Session(sys.argv[1])

    async def told():
        while await session.lines() is not None:
            pass

    async def fingers(*all, after=20):  # (number, x, y, state)
        global now
        now += after
        await session.send(f'F {now} ' + ' '.join(f'{n} {x} {y} {state} 20 24 512' for n, x, y, state in all))
        await asyncio.sleep(0.15)

    async def reads(what, seconds=60):
        for _ in range(seconds * 5):
            if out.exists() and what in out.read_text():
                return
            await asyncio.sleep(0.2)
        raise SystemExit(f'"{what}" has not come:\n{out.read_text() if out.exists() else ""}')

    following = asyncio.ensure_future(told())
    out.unlink(missing_ok=True)
    await session.send('z 1280 800')
    await session.send('T 10')
    await session.send('m 640 600 0')
    await asyncio.sleep(1)
    await session.send('r\tC:\\t\\touch.exe\tC:\\t\\touch.txt')
    await reads('ready')
    await asyncio.sleep(3)

    def note(text):
        with out.open('a') as f:
            f.write(f'-- {text}\n')

    # Who takes pointers gets two of them, together and apart.
    await fingers((0, 150, 150, 1))
    await fingers((1, 250, 150, 1))
    await fingers((0, 140, 160, 2), (1, 260, 160, 2))
    await fingers((0, 140, 160, 3))
    await fingers((1, 260, 160, 4))
    # WM_TOUCH, and the mouse for the first.
    await fingers((0, 400, 150, 1))
    await fingers((1, 500, 150, 1))
    await fingers((0, 410, 160, 2))
    await fingers((1, 500, 150, 3))
    await fingers((0, 410, 160, 3))
    # Gestures: apart, along, and a tap with two.
    for apart in ([(0, 680, 200), (1, 720, 200)], [(0, 660, 200), (1, 740, 200)], [(0, 640, 200), (1, 760, 200)]):
        state = 1 if apart[0][1] == 680 else 2
        await fingers(*((*f, state) for f in apart))
    await fingers((0, 640, 200, 3), (1, 760, 200, 3))
    await fingers((0, 700, 250, 1), after=1000)
    await fingers((0, 700, 230, 2))
    await fingers((0, 700, 200, 2))
    await fingers((0, 700, 200, 3), after=200)
    await fingers((0, 680, 200, 1), (1, 720, 200, 1), after=1000)
    await fingers((0, 680, 200, 3), (1, 720, 200, 3))
    # The mouse: a tap, two, one that is held, one that is held and moves.
    await fingers((0, 900, 150, 1), after=1000)
    await fingers((0, 902, 151, 3))
    await fingers((0, 920, 200, 1), after=1000)
    await fingers((0, 920, 200, 3))
    await fingers((0, 925, 204, 1), after=100)
    await fingers((0, 925, 204, 3))
    await fingers((0, 900, 150, 1), after=1000)
    await fingers((0, 900, 150, 3), after=700)
    await fingers((0, 900, 150, 1), after=1000)
    await fingers((0, 920, 170, 2), after=700)
    await fingers((0, 960, 190, 2))
    await fingers((0, 960, 190, 3))
    # One finger scrolls, two enlarge. It has come to rest when it is let go, so nothing rolls on.
    for state, y in (1, 280), (2, 260), (2, 200), (2, 145), (3, 145):
        await fingers((0, 950, y, state), after=1000 if state != 2 else 20)
    await reads('plain: wheel')
    await fingers((0, 930, 200, 1), (1, 970, 200, 1), after=1000)
    await fingers((0, 900, 200, 2), (1, 1000, 200, 2))
    await fingers((0, 900, 200, 3), (1, 1000, 200, 3))
    await reads('with Ctrl 1')
    # Thrown, it rolls on; what was begun is not done when the finger is taken away.
    for state, y in (1, 280), (2, 260), (2, 200), (3, 200):
        await fingers((0, 950, y, state))
    await asyncio.sleep(4)
    await fingers((0, 900, 150, 1), after=1000)
    await fingers((0, 900, 150, 4))
    following.cancel()
    print(out.read_text(), end='')

asyncio.run(main())
