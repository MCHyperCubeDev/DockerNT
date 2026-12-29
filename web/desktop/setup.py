#!/usr/bin/env python3
"""The page that asks where Windows comes from, before there is a desktop to show. Ends with 0 when Windows is installed.

    web/desktop/setup.py DATA --entry entry.sh [--host-folder DIR] [--port 8080] [--container] [--add-x86]

entry.sh does the work; what it writes is the progress. With --host-folder the files of the Windows around this can be taken.
Its registry is locked, and only a program of that Windows gets a copy: dockernt.ps1 and dockernt.sh wait for the file hives/request in
the folder, and answer with hives/answer: "ok" and the language of that Windows, or something else.

With --add-x86 there is a Windows from before 1.1, and only its missing part for 32-bit programs is asked for. Who has nothing it could
come from can install Windows anew there: "anew" in the request.
"""
import argparse
import asyncio
import json
import os
import re
import sys
import time
from pathlib import Path

from gateway import Gateway, listen, password_of

LANGUAGES = {'en-US': 'English', 'zh-CN': '简体中文'}  # what can be downloaded: scripts/win11_x64_image*.json
LANGUAGE = re.compile(r'[A-Za-z]{2,3}(-[A-Za-z0-9]{2,8}){1,2}')
LARGEST = 20 << 30  # bytes of an image that is sent here
DOWNLOAD, INSTALLED, X86 = 6_400_000_000, 5_500_000_000, 1_600_000_000  # what they take at most, in bytes


def check_of(text):
    """What pocketnt --check found: [ok, missing or limited, name, why]."""
    lines = [line.split(' ', 2) for line in text.splitlines()]
    return [[*line, ''][:3] for line in lines if len(line) > 1 and line[0] in ('ok', 'missing', 'limited')]


class Setup(Gateway):
    PAGES = {'/': ('setup.html', 'text/html; charset=utf-8')}

    def __init__(self, password, secure, cookie, data, entry, host_folder, adds):
        super().__init__('', password, secure, cookie)
        self.data, self.entry, self.host_folder, self.adds = data, entry, host_folder, adds
        self.anew = False  # chosen this time
        self.state = {'phase': 'choose', 'step': '', 'done': 0, 'total': 0, 'error': '',
                      'local': bool(host_folder), 'languages': LANGUAGES, 'check': check_of(os.environ.get('WEBNT_CHECK', '')), 'adds': adds,
                      'needs': {'download': DOWNLOAD + INSTALLED, 'image': INSTALLED},
                      'needs_x86': {'download': DOWNLOAD + X86, 'image': X86}}
        self.finished = asyncio.Event()
        self.busy = False
        self.task = None

    def told(self):
        return {'phase': self.state['phase'], 'setup': dict(self.state, free=self.free(), anew=self.anew)}

    def free(self):
        room = os.statvfs(self.data)
        return room.f_bavail * room.f_frsize

    def make_sure_of(self, needed):
        if self.free() < needed:
            print(f'{needed / 1e9:.1f} GB are needed, {self.free() / 1e9:.1f} GB are free.', file=sys.stderr, flush=True)
            raise ValueError('space')

    def room_for(self):
        return INSTALLED if self.anew or not self.adds else X86

    async def request(self, reader, writer, method, path, headers):
        if method == 'POST' and path in ('/install', '/image'):
            if not self.known(headers):
                return await self.answer(writer, 401)
            # A page of another site cannot send this header: the browser would ask first, and gets no permission. The header
            # Origin is no measure here: it may come as "null", or with another Host behind a proxy.
            if headers.get('x-webnt') != '1':
                print(f'failed: a request for {path} without the header X-WebNT', file=sys.stderr, flush=True)
                return await self.answer(writer, 403, b'The page is not of this version. Load it again.')
            length = int(headers.get('content-length', '0'))
            if self.busy:
                return await self.answer(writer, 409)
            if any(c[0] == 'missing' for c in self.state['check']):
                return await self.answer(writer, 409, b'Windows programs cannot run here.')
            self.busy = True
            self.anew = path == '/image' and headers['?'] == 'anew'
            try:
                work = await (self.upload(reader, length) if path == '/image' else self.chosen(reader, length))
            except BaseException as e:
                self.busy = False
                # In the state too: a browser that is still sending the file does not get to read the answer.
                self.failed(str(e) if isinstance(e, ValueError) else 'upload')
                if not isinstance(e, ValueError):
                    raise
                return await self.answer(writer, 400, str(e).encode())
            self.step({'local': 'copy' if self.adds and not self.anew else 'permission', 'image': 'install'}.get(work[0], work[0]))
            self.task = asyncio.create_task(self.install(*work))
            return await self.answer(writer, 202)
        await super().request(reader, writer, method, path, headers)

    def failed(self, text):
        print(f'failed: {text}', file=sys.stderr, flush=True)  # dockernt.sh and dockernt.ps1 show these lines
        self.state.update(phase='choose', error=text)

    def step(self, name, total=0):
        self.state.update(phase='working', step=name, done=0, total=total, error='')

    async def chosen(self, reader, length):
        if not 0 < length <= 4096:
            raise ValueError('too long')
        what = json.loads(await asyncio.wait_for(reader.readexactly(length), 10))
        self.anew = what.get('anew') is True
        source, language = what.get('source'), str(what.get('language', ''))
        if source not in ('download', 'local') or (source == 'local' and not self.host_folder):
            raise ValueError('no such source')
        if source == 'download' and language not in LANGUAGES:
            raise ValueError('no such language')
        if source == 'download':
            part = self.data / 'windows.esd.part'  # of a download that broke off
            self.make_sure_of(DOWNLOAD + self.room_for() - (part.stat().st_size if part.exists() else 0))
        return source, language

    async def upload(self, reader, length):
        """An ISO, ESD or WIM file, as it is in the request's body."""
        if not 0 < length <= LARGEST:
            raise ValueError('no such file')
        self.make_sure_of(length + self.room_for())
        self.step('upload', length)
        file = self.data / 'image'
        try:
            with open(file, 'wb') as out:
                left = length
                while left:
                    block = await asyncio.wait_for(reader.read(min(left, 1 << 20)), 60)
                    if not block:
                        raise ConnectionError('the browser went away')
                    out.write(block)
                    left -= len(block)
                    self.state['done'] = length - left
        except BaseException:
            file.unlink(missing_ok=True)
            raise
        return 'image', ''

    async def hives(self):
        """Has the Windows around this write a copy of its registry. Returns its language, or nothing."""
        folder = Path(self.host_folder, 'hives')
        self.step('permission')
        (folder / 'answer').unlink(missing_ok=True)
        (folder / 'request').touch()
        until = time.monotonic() + 600
        while not (folder / 'answer').exists():
            if time.monotonic() > until:
                (folder / 'request').unlink(missing_ok=True)
                return ''
            await asyncio.sleep(0.3)
        await asyncio.sleep(0.2)  # until it is written
        word, _, language = (folder / 'answer').read_text(encoding='utf-8-sig').strip().partition(' ')
        return language if word == 'ok' and LANGUAGE.fullmatch(language) else ''

    async def install(self, source, language):
        try:
            if self.adds and not self.anew:
                work = ['x86', source]
            elif source == 'local' and not (language := await self.hives()):
                return self.failed('permission')
            else:
                work = [source, language] if language else [source]
            error = ''
            env = dict(os.environ, WEBNT_RAW='1', WEBNT_IMAGE=str(self.data / 'image'))
            run = await asyncio.create_subprocess_exec(self.entry, *work, env=env,
                                                       stdout=asyncio.subprocess.PIPE, stderr=asyncio.subprocess.STDOUT)
            async for raw in run.stdout:
                word, _, rest = raw.decode('utf-8', 'replace').strip().partition(' ')
                if word == 'step':
                    self.step(rest)
                elif word in ('total', 'done') and rest.isdigit():
                    self.state[word] = int(rest)
                elif word == 'error':
                    error = rest
                elif word not in ('skipped', 'ok'):
                    print(word, rest, file=sys.stderr, flush=True)
            if await run.wait():
                return self.failed(error or 'The files could not be installed.')
            self.state.update(phase='starting', step='')
            asyncio.get_running_loop().call_later(2, self.finished.set)  # the page asks once more
        except Exception as e:  # whatever it is, the page has to hear of it
            self.failed(str(e) or type(e).__name__)
        finally:
            (self.data / 'image').unlink(missing_ok=True)
            self.busy = False


async def main():
    parser = argparse.ArgumentParser(description='Asks in a browser where Windows comes from, and installs it.')
    parser.add_argument('data', type=Path)
    parser.add_argument('--entry', required=True)
    parser.add_argument('--host-folder', default='')
    parser.add_argument('--port', type=int, default=8080)
    parser.add_argument('--container', action='store_true', help='as for gateway.py')
    parser.add_argument('--add-x86', action='store_true', help='only the part for 32-bit programs is missing')
    args = parser.parse_args()
    setup = Setup(password_of(), False, os.environ.get('WEBNT_COOKIE'), args.data, args.entry, args.host_folder, args.add_x86)
    server = await listen(setup, '0.0.0.0' if args.container else '127.0.0.1', args.port)
    async with server:
        await setup.finished.wait()


if __name__ == '__main__':
    try:
        asyncio.run(main())
    except KeyboardInterrupt:
        sys.exit(130)
