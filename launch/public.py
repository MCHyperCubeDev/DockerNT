#!/usr/bin/env python3
"""A desktop for everybody (DOCKERNT_PUBLIC): some minutes after the last one has gone, Windows is again what it was at first.

    launch/public.py run ROOT COMMAND...     runs COMMAND, the desktop, again and again, and undoes in between what was done in it
    launch/public.py restore ROOT            undoes it now; nothing may run in ROOT
    launch/public.py take ROOT               what is in ROOT now is what it goes back to

A second Windows would take gigabytes and minutes. Instead ROOT.pristine/files has a second name for each file, a hard link, whose name is
the inode's number. The kernel (kernel/src/pristine.cpp) puts a copy into ROOT.pristine/copies before a program may write to one, and takes
that name away. What else has happened is seen by comparing names, inodes and times with ROOT.pristine/manifest: Linux changes a file's
ctime with whatever is done to it, and no program can set it.
"""
import base64
import ctypes
import glob
import json
import os
import shutil
import signal
import stat
import struct
import subprocess
import sys
import time

EVERYBODY_GONE = 76     # what the desktop ends with then: web/desktop/gateway.py
ACCESS_CHANGED = 77     # and when it is not to be public any more, or in another way: entry.sh starts all again
FAILED_SOON = 60        # seconds: a desktop that ends by itself before is not started again
SETTLED = 0.3           # of a processor: below this a Windows that starts for the first time is done
AT_LEAST, AT_MOST = 20, 180  # seconds for that


def say(text):
    print(text, flush=True)


# ---- files ----

def extras(path):
    """The extended attributes: Windows' own attributes and permissions."""
    try:
        return {name: base64.b64encode(os.getxattr(path, name, follow_symlinks=False)).decode()
                for name in sorted(os.listxattr(path, follow_symlinks=False)) if name.startswith('user.')}
    except OSError:
        return {}


def set_like(path, mode, mtime, wanted):
    """As it was, whatever was changed beside the contents."""
    now = os.lstat(path)
    if stat.S_IMODE(now.st_mode) != mode:
        os.chmod(path, mode)
    have = extras(path)
    for name in have.keys() - wanted.keys():
        os.removexattr(path, name)
    for name, value in wanted.items():
        if have.get(name) != value:
            os.setxattr(path, name, base64.b64decode(value))
    if now.st_mtime_ns != mtime:
        os.utime(path, ns=(now.st_atime_ns, mtime))


class Pristine:
    """manifest: "dirs", by path below the root: [mode, mtime, ctime, extended attributes, what is in it: by name the inode's number of a file,
    the target of a link, or null for a directory]; "inodes", by number: [size, mode, mtime, ctime, extended attributes]; "stale": what is in copies/, but only for the manifest before this one."""

    def __init__(self, root):
        self.root = os.path.realpath(root)
        self.at = self.root + '.pristine'
        self.files, self.copies, self.manifest = (f'{self.at}/{name}' for name in ('files', 'copies', 'manifest'))

    def load(self):
        try:
            with open(self.manifest) as f:
                made = json.load(f)
        except FileNotFoundError:
            return None
        made['inodes'] = {int(number): about for number, about in made['inodes'].items()}
        for name in made['stale']:  # this was ended before it could do that
            if os.path.lexists(f'{self.copies}/{name}'):
                os.unlink(f'{self.copies}/{name}')
        return made

    def save(self, dirs, inodes):
        stale = os.listdir(self.copies)
        with open(self.manifest + '.new', 'w') as f:
            json.dump({'dirs': dirs, 'inodes': inodes, 'stale': stale}, f, separators=(',', ':'))
            f.flush()
            os.fsync(f.fileno())
        os.rename(self.manifest + '.new', self.manifest)
        for name in stale:  # they are files of the root now
            os.unlink(f'{self.copies}/{name}')
        for name in os.listdir(self.files):
            if int(name) not in inodes:
                os.unlink(f'{self.files}/{name}')
        if stale:  # from now on there may be others with these names
            self.save(dirs, inodes)

    def take(self):
        old = self.load() or {'dirs': {}, 'inodes': {}}
        os.makedirs(self.files, exist_ok=True)
        os.makedirs(self.copies, exist_ok=True)
        linked = {int(name) for name in os.listdir(self.files)}
        dirs, inodes = {}, {}

        def look(path, below):
            kids = {}
            with os.scandir(path) as entries:
                entries = list(entries)
            for e in entries:
                if e.is_symlink():
                    kids[e.name] = os.readlink(e.path)
                elif e.is_dir():
                    kids[e.name] = None
                    look(e.path, f'{below}{e.name}/')
                elif e.is_file():
                    s = e.stat(follow_symlinks=False)
                    kids[e.name] = number = s.st_ino
                    if number in inodes:
                        continue
                    if number not in linked:
                        os.link(e.path, f'{self.files}/{number}', follow_symlinks=False)
                        s = os.lstat(e.path)
                    before = old['inodes'].get(number)
                    same = before and before[3] == s.st_ctime_ns
                    inodes[number] = before if same else [s.st_size, stat.S_IMODE(s.st_mode), s.st_mtime_ns, s.st_ctime_ns, extras(e.path)]
            s, before = os.lstat(path), old['dirs'].get(below)
            same = before and before[2] == s.st_ctime_ns
            dirs[below] = [stat.S_IMODE(s.st_mode), s.st_mtime_ns, s.st_ctime_ns, before[3] if same else extras(path), kids]
        look(self.root, '')
        self.save(dirs, inodes)
        return len(inodes)

    def restore(self):
        """The number of files that were not as they had been. None if nothing has ever been taken."""
        made = self.load()
        if not made:
            return None
        dirs, inodes = made['dirs'], made['inodes']
        copied = {int(name) for name in os.listdir(self.copies) if name.isdigit()}
        # Where there is a copy, that is it: a number in files/ may already be that of a copy, if this was ended in the middle before.
        linked = {int(name) for name in os.listdir(self.files)} - copied
        done = {}               # the number of a file's inode, and of the one it has from now on
        touched = {}            # one path of each of these, by the new number
        undone = 0

        def put(path, number, there):
            """The file as it was, at this path, where the inode `there` is now, if any."""
            size, mode, mtime, _, attributes = inodes[number]
            if number not in done:
                source = f'{self.files if number in linked else self.copies}/{number}'
                s = os.lstat(source)
                if s.st_size != size:
                    raise OSError(f'{path[len(self.root):]} was not kept as it had been')
                set_like(source, mode, mtime, attributes)
                if number not in linked and not os.path.lexists(f'{self.files}/{s.st_ino}'):
                    os.link(source, f'{self.files}/{s.st_ino}')
                done[number] = s.st_ino
            now = done[number]
            if there != now:
                if there is not None:
                    os.unlink(path)
                os.link(f'{self.files}/{now}', path)
            touched[now] = path
            return now

        def look(path, below):
            nonlocal undone
            mode, mtime, ctime, attributes, kids = dirs[below]
            missing = dict(kids)
            with os.scandir(path) as entries:
                entries = list(entries)
            for e in entries:
                kind = 'link' if e.is_symlink() else 'dir' if e.is_dir() else 'file'
                was = kids.get(e.name, '')
                if e.name not in kids or kind != ('dir' if was is None else 'link' if isinstance(was, str) else 'file') \
                        or kind == 'link' and os.readlink(e.path) != was:
                    undone += 1
                    shutil.rmtree(e.path) if kind == 'dir' else os.unlink(e.path)
                    continue
                del missing[e.name]
                if kind == 'dir':
                    look(e.path, f'{below}{e.name}/')
                elif kind == 'file':
                    s = e.stat(follow_symlinks=False)
                    if s.st_ino != was or was not in linked or s.st_ctime_ns != inodes[was][3]:
                        undone += 1
                        kids[e.name] = put(e.path, was, s.st_ino)
            for name, was in missing.items():
                undone += 1
                if was is None:
                    os.mkdir(f'{path}/{name}')
                    look(f'{path}/{name}', f'{below}{name}/')
                elif isinstance(was, str):
                    os.symlink(was, f'{path}/{name}')
                else:
                    kids[name] = put(f'{path}/{name}', was, None)
            s = os.lstat(path)
            if s.st_ctime_ns != ctime:
                set_like(path, mode, mtime, attributes)
                dirs[below][2] = os.lstat(path).st_ctime_ns
        look(self.root, '')
        moved = [number for number, now in done.items() if number != now]
        if done:
            new = {now: inodes[number] for number, now in done.items()}
            for number in moved:
                del inodes[number]
            inodes.update(new)
        # What was in copies/ stays there until the manifest says that it is in files/, and then has one name less: that is another ctime.
        for _ in range(2 if moved else 1):
            for now, path in touched.items():
                inodes[now][3] = os.lstat(path).st_ctime_ns
            self.save(dirs, inodes)
        self.beside(inodes)
        return undone

    def beside(self, inodes):
        """What the kernel keeps next to the root, of files that are gone: prepared DLLs, the list of changes and the logs."""
        for path in glob.glob(glob.escape(self.root) + '.images/????????????????'):
            with open(path, 'rb') as f:
                f.seek(max(0, os.fstat(f.fileno()).st_size - 4096))
                tail = f.read(32)  # Origin in kernel/src/image.cpp
            if len(tail) < 32 or struct.unpack_from('<Q', tail, 24)[0] not in inodes:
                os.unlink(path)
        for path in [*glob.glob(glob.escape(self.root) + '.usn-*'), *glob.glob(glob.escape(os.path.dirname(self.root)) + '/out/desktop.*')]:
            os.unlink(path)


# ---- processes ----

def descendants():
    """All that has been started from here and runs: who was left by its parent has become our own child."""
    parents, times = {}, {}
    for name in os.listdir('/proc'):
        if name.isdigit():
            try:
                with open(f'/proc/{name}/stat') as f:
                    fields = f.read().rpartition(')')[2].split()
            except OSError:
                continue
            if fields[0] != 'Z':
                parents.setdefault(int(fields[1]), []).append(int(name))
                times[int(name)] = int(fields[11]) + int(fields[12])
    found, more = {}, [os.getpid()]
    while more:
        for pid in parents.get(more.pop(), []):
            if pid not in found:
                found[pid] = times[pid]
                more.append(pid)
    return found


def end_all():
    """No program may write once files are put back."""
    began = time.monotonic()
    while left := descendants():
        for pid in left:
            try:
                os.kill(pid, signal.SIGKILL if time.monotonic() - began > 1 else signal.SIGTERM)
            except ProcessLookupError:
                pass
        if time.monotonic() - began > 30:
            raise OSError(f'{len(left)} programs do not end')
        time.sleep(0.05)
        reap()
    reap()


def reap():
    try:
        while os.waitpid(-1, os.WNOHANG)[0]:
            pass
    except ChildProcessError:
        pass


def start(command, **environment):
    return subprocess.Popen(command, env=dict(os.environ, **environment)).pid


def ended(pid):
    """What it ended with, once it has. Meanwhile others end, too."""
    while True:
        one, status = os.waitpid(-1, 0)
        if one == pid:
            return os.waitstatus_to_exitcode(status)


def first_start(command):
    """Windows makes accounts, a profile and caches when it runs for the first time. Nobody is to wait for that again each time."""
    say('Windows starts for the first time. The page is there in a minute or two.')
    pid, began, before, quiet = start(command, WEBNT_NOBODY='1'), time.monotonic(), {}, 0
    ticks = os.sysconf('SC_CLK_TCK')
    while time.monotonic() - began < AT_MOST:
        time.sleep(5)
        times = descendants()
        if pid not in times:
            break
        used, before = sum(max(0, now - before.get(one, 0)) for one, now in times.items()), times
        quiet = quiet + 1 if used < SETTLED * 5 * ticks else 0  # it may only wait for something for a moment
        if time.monotonic() - began > AT_LEAST and quiet >= 3:
            break
    say(f'Its first start took {time.monotonic() - began:.0f} s.')
    end_all()


def run(root, command):
    ctypes.CDLL(None, use_errno=True).prctl(36, 1, 0, 0, 0)  # PR_SET_CHILD_SUBREAPER

    def stop(*_):
        signal.signal(signal.SIGTERM, signal.SIG_IGN)
        end_all()
        os._exit(143)
    signal.signal(signal.SIGTERM, stop)
    signal.signal(signal.SIGINT, stop)
    pristine = Pristine(root)
    began = time.monotonic()
    fresh = not os.path.exists(pristine.manifest)
    count = pristine.take()
    if fresh and not os.path.exists(f'{root}/Windows/System32/config/POCKETNT.JOURNAL'):
        first_start(command)
        count = pristine.take()
    say(f'Public: Windows goes back to what it is now, {count} files. That took {time.monotonic() - began:.1f} s.')
    while True:
        began = time.monotonic()
        code = ended(start(command))
        ran = time.monotonic() - began
        end_all()
        if code == ACCESS_CHANGED or code != EVERYBODY_GONE and ran < FAILED_SOON:
            return code
        began = time.monotonic()
        undone = pristine.restore()
        say(f'Public: Windows is as it was. {undone} changes were undone in {time.monotonic() - began:.1f} s.')


def main():
    what, root, *command = sys.argv[1:]
    try:
        if what == 'run':
            return run(root, command)
        done = getattr(Pristine(root), {'take': 'take', 'restore': 'restore'}[what])()
        if done is not None:
            say(f'Public: {done} {"files" if what == "take" else "changes were undone"}.')
        return 0
    except OSError as e:
        say(f'failed: public: {e}')
        return 1


if __name__ == '__main__':
    sys.exit(main())
