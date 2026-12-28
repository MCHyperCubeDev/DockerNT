#!/usr/bin/env python3
"""Writes what a session shows (pocketnt --session NAME) to a PNG file, straight from the kernel's frame buffer.

    scripts/desktop_picture.py NAME FILE [--size 1280x800] [--wait 60] [--settle 8]
                               [--run 'explorer.exe C:/Windows'] [--input LINE]...

Waits until something has drawn a desktop and, with --run, until that program has a window; then for it to settle. Input
lines (kernel/src/win32k/input.cpp) come after that. Fails if it does not come to it; the picture is written all the same.
"""
import argparse
import asyncio
import re
import struct
import sys
import time
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / 'web/desktop'))
from gateway import Session  # noqa: E402


def png(width, height, rows):
    def chunk(kind, body):
        return struct.pack('>I', len(body)) + kind + body + struct.pack('>I', zlib.crc32(kind + body))
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>2I5B', width, height, 8, 2, 0, 0, 0)) +
            chunk(b'IDAT', zlib.compress(b''.join(b'\0' + row for row in rows), 6)) + chunk(b'IEND', b''))


def rows_of(session):
    for y in range(session.height):
        at = session.offset + y * session.stride
        bgrx = session.memory[at:at + session.width * 4]
        rgb = bytearray(session.width * 3)
        rgb[0::3], rgb[1::3], rgb[2::3] = bgrx[2::4], bgrx[1::4], bgrx[0::4]
        yield bytes(rgb)


def colours(session):
    """How many colours the busiest line has. The kernel's own background has one or two in a line."""
    most = 0
    for y in range(0, session.height, 7):
        at = session.offset + y * session.stride
        most = max(most, len(set(struct.unpack(f'<{session.width}I', session.memory[at:at + session.width * 4]))))
    return most


async def main():
    parser = argparse.ArgumentParser(description='Writes what a session shows to a PNG file.')
    parser.add_argument('session')
    parser.add_argument('file', type=Path)
    parser.add_argument('--size', default='1280x800')
    parser.add_argument('--wait', type=float, default=60, help='seconds for something to be drawn')
    parser.add_argument('--settle', type=float, default=8, help='seconds more')
    parser.add_argument('--run', help='a program to start, with arguments: tabs between them, or spaces if there is no tab')
    parser.add_argument('--title', default='', help='a regular expression for what the title of its window comes to')
    parser.add_argument('--input', action='append', default=[], help='a line as win32k/input.cpp has it, or: wait SECONDS')
    parser.add_argument('--then', default='', help='what the title of a window comes to after the input lines')
    args = parser.parse_args()
    session = Session(args.session)
    await session.send('z ' + args.size.replace('x', ' '))
    words = args.run.split('\t' if '\t' in args.run else None) if args.run else []
    program = words[0].rpartition('\\')[2] if words else ''
    if program:
        await session.send('\t'.join(['r', *words]))
    windows = {}

    async def follow():
        while (lines := await session.lines()) is not None:
            for line in lines:
                if line.startswith('l '):  # l <hwnd> <minimized><TAB>program<TAB>title
                    number, path, title = line.split('\t', 2)
                    windows[number.split()[1]] = (path, title)
                elif line.startswith('- '):
                    windows.pop(line[2:], None)

    def there():
        return (session.memory and colours(session) >= 20 and
                (not program or any(path.lower().endswith('\\' + program.lower()) and re.search(args.title, title) for path, title in windows.values())))

    following = asyncio.ensure_future(follow())
    until = time.monotonic() + args.wait
    while time.monotonic() < until and not following.done() and not there():
        await asyncio.sleep(0.5)
    came = there()
    wanted = 'the window'
    await asyncio.sleep(args.settle)
    if args.input and not following.done():
        for line in args.input:
            if line.startswith('wait '):
                await asyncio.sleep(float(line[5:]))
            else:
                await session.send(line)
        until = time.monotonic() + args.wait
        while args.then and came and not any(re.search(args.then, title) for _, title in windows.values()):
            if time.monotonic() > until or following.done():
                came, wanted = False, f'"{args.then}"'
            await asyncio.sleep(0.5)
        await asyncio.sleep(3)
    ended = following.done()
    following.cancel()
    if not session.memory:
        raise SystemExit('the session shows nothing')
    with session.still():
        n, rows = colours(session), list(rows_of(session))
    args.file.write_bytes(png(session.width, session.height, rows))
    print(f'{args.file}: {session.width}x{session.height}, {n} colours in one line' + (', and the session has ended' if ended else ''))
    for path, title in windows.values():
        print(f'    {title}  ({path})')
    if not came:
        raise SystemExit(f'{program} has not shown {wanted}' if program and n >= 20 else 'nothing has drawn a desktop')


if __name__ == '__main__':
    asyncio.run(main())
