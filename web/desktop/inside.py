"""Files that Windows' programs have written, for gateway.py: they are only read where they are said to be, inside of Windows."""
import os
import stat

ROOT = os.environ.get('WEBNT_ROOT', '')     # Windows' folder; scripts/run_desktop_x64.sh says so. Without it, in tests, all is taken.


def where(fd):
    return os.readlink(f'/proc/self/fd/{fd}')


def check(fd):
    """Raises PermissionError if what is open is not in Windows. The folder is looked at the same way, for the sake of the links on the way to it."""
    if not ROOT:
        return
    top = os.open(ROOT, os.O_PATH | os.O_CLOEXEC)
    try:
        if not where(fd).startswith(where(top).rstrip('/') + '/'):
            raise PermissionError(1, 'not in Windows')
    finally:
        os.close(top)


def inside(file, mode='rb', **more):
    """open(), for reading."""
    fd = os.open(file, os.O_RDONLY | os.O_CLOEXEC | os.O_NONBLOCK)
    try:
        check(fd)
        if not stat.S_ISREG(os.fstat(fd).st_mode):
            raise PermissionError(1, 'no file')
        return os.fdopen(fd, mode, **more)
    except BaseException:
        os.close(fd)
        raise
