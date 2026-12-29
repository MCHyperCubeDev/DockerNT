#!/usr/bin/env python3
"""Whether a public desktop goes back to what it was (launch/public.py): files of all kinds, what the kernel keeps of those that programs
write to, and the whole of it, from the page that is closed to the next one. Needs what scripts/test_x64_kernel.sh has built; no Windows.

    tests/x64/goes_back.py [HOW MANY FILES, for the time that it takes]
"""
import asyncio
import base64
import os
import random
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(HERE / 'launch'), str(HERE / 'web/desktop')]
from public import Pristine, extras  # noqa: E402

BUILT = HERE / 'build/x64/kernel/rootfs'
KERNEL = HERE / 'build/linux-x64/pocketnt'


def picture(root):
    """All that can be seen of a folder."""
    out = {}
    for at, dirs, files in os.walk(root):
        for name in [*dirs, *files, '.']:
            path = os.path.join(at, name)
            s = os.lstat(path)
            what = os.readlink(path) if os.path.islink(path) else Path(path).read_bytes() if os.path.isfile(path) else None
            out[os.path.relpath(path, root)] = what, s.st_mode, None if os.path.islink(path) else s.st_mtime_ns, extras(path)
    return out


def keep(root, path):
    """What the kernel does before a program writes to a file."""
    number = os.lstat(path).st_ino
    file, copy = f'{root}.pristine/files/{number}', f'{root}.pristine/copies/{number}'
    if os.path.lexists(file):
        shutil.copyfile(file, copy)
        os.unlink(file)


def damage(root, rng):
    """What programs may do to a folder."""
    files = [p for p in Path(root).rglob('*') if p.is_file() and not p.is_symlink()]
    dirs = [p for p in Path(root).rglob('*') if p.is_dir() and not p.is_symlink()]
    links = [p for p in Path(root).rglob('*') if p.is_symlink()]
    for p in rng.sample(files, 60):
        if not p.exists():
            continue
        what = rng.randrange(8)
        if what == 0:
            p.unlink()
        elif what == 1:
            p.rename(p.with_name(p.name + '.renamed'))
        elif what == 2:
            keep(root, p)
            with open(p, 'ab') as f:
                f.write(b'more')
        elif what == 3:
            keep(root, p)
            p.write_bytes(b'')
            p.rename(rng.choice([d for d in dirs if d.exists()]) / 'moved')
        elif what == 4:  # as programs save: another file takes its place
            p.with_name('new').write_bytes(b'another')
            p.with_name('new').rename(p)
        elif what == 5:
            os.setxattr(p, 'user.nt.attributes', b'\1\0\0\0')
            os.utime(p, (1, 1))
        elif what == 6:
            keep(root, p)
            p.write_bytes(b'gone')
            p.unlink()
            p.with_name('fresh').write_bytes(b'may get the number of the one that is gone')
        else:
            p.unlink()
            p.mkdir()
            (p / 'inside').write_bytes(b'x')
    for d in rng.sample(dirs, 3):
        if d.exists():
            shutil.rmtree(d)
    if links[0].is_symlink():
        links[0].unlink()
        links[0].symlink_to('/etc')
    (Path(root) / 'visitor').mkdir(exist_ok=True)
    (Path(root) / 'visitor/link').symlink_to(HERE)  # nothing behind it may be touched


def files_of_all_kinds(folder, seed):
    rng = random.Random(seed)
    root = f'{folder}/tree{seed}'
    dirs = [Path(root)]
    dirs[0].mkdir()
    for n in range(40):
        dirs.append(rng.choice(dirs) / f'folder {n} 文件')
        dirs[-1].mkdir()
    for n in range(600):
        p = rng.choice(dirs) / f'file {n}'
        p.write_bytes(rng.randbytes(rng.randrange(3000)))
        if n % 7 == 0:
            os.setxattr(p, 'user.nt.security', rng.randbytes(20))
        if n % 50 == 0:
            os.link(p, rng.choice(dirs) / f'second name {n}')
        if n % 60 == 0:
            (rng.choice(dirs) / f'link {n}').symlink_to(f'//{p}')
    pristine = Pristine(root)
    pristine.take()
    first = picture(root)
    for again in range(8):
        damage(root, rng)
        if again == 5:  # it is ended in the middle of it, before the manifest is written
            whole, pristine.save = pristine.save, lambda *_: (_ for _ in ()).throw(KeyboardInterrupt)
            try:
                pristine.restore()
            except KeyboardInterrupt:
                pristine.save = whole
        assert pristine.restore() > 0
        now = picture(root)
        assert now == first, [k for k in now.keys() | first.keys() if now.get(k) != first.get(k)][:10]
        assert pristine.restore() == 0, 'something is put back each time'
        assert not os.listdir(pristine.copies)


def how_long(folder, many):
    root = f'{folder}/large'
    for n in range(many):
        if n % 12 == 0:
            at = f'{root}/{n // 1200}/{n // 12}'
            os.makedirs(at)
        with open(f'{at}/{n}', 'wb') as f:
            f.write(b'x')
    pristine = Pristine(root)
    began = time.monotonic()
    pristine.take()
    taken = time.monotonic()
    rng = random.Random(1)
    for n in rng.sample(range(many), 1000):
        path = f'{root}/{n // 1200}/{n // 12}/{n}'
        keep(root, path)
        Path(path).write_bytes(b'other')
    changed = time.monotonic()
    assert pristine.restore() == 1000
    print(f'        {many} files: {taken - began:.1f} s once, {time.monotonic() - changed:.1f} s to go back with 1000 changes')
    shutil.rmtree(root)


def app_of(folder):
    """As scripts/build_package.sh makes it, with a program of the test instead of the shell."""
    app = folder / 'app'
    (app / 'scripts').mkdir(parents=True)
    shutil.copytree(HERE / 'web/desktop', app / 'web/desktop')
    for file in ('launch/entry.sh', 'launch/public.py', 'build/linux-x64/pocketnt', 'build/linux-x64/pntgpu'):
        shutil.copy(HERE / file, app)
    shutil.copy(HERE / 'scripts/run_desktop_x64.sh', app / 'scripts')
    shutil.copy(BUILT / 'write.exe', app / 'pntshell.exe')
    for name in ('pntaudio', 'pntd3d', 'pntsxs', 'pntui', 'pntaudio32', 'pntd3d32', 'pntsxs32', 'pntui32'):
        (app / f'{name}.dll').write_bytes(b'')
    data = folder / 'data'
    shutil.copytree(BUILT, data / 'rootfs', symlinks=True)
    (data / 'rootfs/notes.txt').write_bytes(b'first\n')
    (data / 'rootfs/Windows/System32/config').mkdir(exist_ok=True)
    return app, data


async def page(port, cookie='', path='/session'):
    """The status, and the connection."""
    reader, writer = await asyncio.open_connection('127.0.0.1', port)
    key = base64.b64encode(os.urandom(16)).decode()
    writer.write(f'GET {path} HTTP/1.1\r\nHost: here\r\nOrigin: http://here\r\nUpgrade: websocket\r\nSec-WebSocket-Key: {key}\r\nCookie: {cookie}\r\n\r\n'.encode())
    head = await asyncio.wait_for(reader.readuntil(b'\r\n\r\n'), 10)
    return int(head.split()[1]), reader, writer


async def the_whole(folder):
    app, data = app_of(folder)
    notes, port, seconds = data / 'rootfs/notes.txt', 20000 + os.getpid() % 20000, 6
    log = folder / 'log'

    def go(**more):
        env = {k: v for k, v in os.environ.items() if not k.startswith(('WEBNT', 'DOCKERNT'))}
        env.update(WEBNT_DATA=str(data), WEBNT_PORT=str(port), WEBNT_GPU='0', DOCKERNT_PUBLIC_MINUTES=str(seconds / 60), **more)
        return subprocess.Popen([app / 'entry.sh', 'run'], env=env, stdout=open(log, 'ab'), stderr=subprocess.STDOUT, start_new_session=True)

    async def until(what, test, most=30):
        began = time.monotonic()
        while time.monotonic() - began < most:
            try:
                if result := await test():
                    print(f'ok      {what}, {time.monotonic() - began:.1f} s')
                    return result
            except (OSError, asyncio.IncompleteReadError):
                pass
            await asyncio.sleep(0.1)
        raise AssertionError(f'{what}\n{log.read_text()}')

    async def opened():
        status, reader, writer = await page(port)
        return status == 101 and (reader, writer)

    async def used(times):
        return notes.read_text() == 'first\n' + 'used\n' * times

    def undone():
        return len(re.findall('Windows is as it was', log.read_text()))

    async def end(process):
        process.terminate()
        process.wait(20)
        for _ in range(100):
            if not subprocess.run(['pgrep', '-f', str(app / 'pocketnt') + '|' + str(app / 'public.py')], capture_output=True).stdout:
                return
            await asyncio.sleep(0.1)
        raise AssertionError('something still runs')

    process = go(DOCKERNT_PUBLIC='1', DOCKERNT_NO_PASSWORD='1')
    try:
        _, writer = await until('the desktop is there without a password, after its first start', opened, 90)
        await until('what the first start did is part of what it goes back to', lambda: used(2))
        (data / 'rootfs/visitor.txt').write_text('mine')
        reader_task = asyncio.ensure_future(_.read())
        await asyncio.sleep(seconds + 3)
        assert not undone(), 'it went back while somebody was there'
        print('ok      it stays while somebody is there')
        writer.close()
        left = time.monotonic()
        await asyncio.sleep(seconds / 2)
        _, writer = await opened()
        writer.close()
        reader_task.cancel()

        async def back():
            return undone() == 1 and not (data / 'rootfs/visitor.txt').exists() and await used(2)
        await until('it went back when everybody had gone', back)
        assert time.monotonic() - left > seconds * 1.4, 'who came back did not get the whole time again'
        await until('the next one can come', opened)
        await asyncio.sleep(1)
        assert undone() == 1
    finally:
        await end(process)
    process = go(DOCKERNT_PUBLIC='1')
    try:
        async def refused():
            return (await page(port))[0] == 401
        await until('with a password if nothing else is said', refused)
        await until('what was open at the end was undone at the start', lambda: used(2))
        await asyncio.sleep(seconds + 3)
        assert undone() == 1, 'it goes back though nobody has been there'
    finally:
        await end(process)
    process = go(DOCKERNT_NO_PASSWORD='1')
    try:
        await until('no longer public: the password is asked for', refused)
        await until('what others have left has gone', lambda: used(2))
        assert not (data / 'rootfs.pristine').exists()
    finally:
        await end(process)
    print(*(line for line in log.read_text().splitlines() if 'ublic' in line), sep='\n')


def main():
    folder = Path(tempfile.mkdtemp(dir=HERE / 'build'))
    try:
        for seed in range(6):
            files_of_all_kinds(folder, seed)
        print('ok      files, folders, links and attributes are as they were')
        how_long(folder, int((*sys.argv[1:], 60000)[0]))
        asyncio.run(the_whole(folder))
    finally:
        shutil.rmtree(folder)
    print('PASS: a public desktop goes back')


if __name__ == '__main__':
    main()
