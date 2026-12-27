#!/usr/bin/env python3
"""Writes what a session shows (pocketnt --session NAME) to a PNG file, straight from the kernel's frame buffer.

    scripts/desktop_picture.py NAME FILE [--size 1280x800] [--wait 60] [--settle 8] [--input LINE]...

Waits until something has drawn a desktop, then for it to settle. Input lines (kernel/src/win32k/input.cpp) are sent
before that. Fails if nothing has been drawn by then; the picture is written all the same.
"""
import argparse
import asyncio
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
    parser.add_argument('--input', action='append', default=[])
    args = parser.parse_args()
    session = Session(args.session)
    await session.send('z ' + args.size.replace('x', ' '))
    for line in args.input:
        await session.send(line)

    async def follow():
        while await session.lines() is not None:
            pass

    following = asyncio.ensure_future(follow())
    until = time.monotonic() + args.wait
    while time.monotonic() < until and not following.done() and (not session.memory or colours(session) < 20):
        await asyncio.sleep(0.5)
    await asyncio.sleep(args.settle)
    ended = following.done()
    following.cancel()
    if not session.memory:
        raise SystemExit('the session shows nothing')
    n = colours(session)
    args.file.write_bytes(png(session.width, session.height, rows_of(session)))
    print(f'{args.file}: {session.width}x{session.height}, {n} colours in one line' + (', and the session has ended' if ended else ''))
    if n < 20:
        raise SystemExit('nothing has drawn a desktop')


if __name__ == '__main__':
    asyncio.run(main())
