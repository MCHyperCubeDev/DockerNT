#!/usr/bin/env python3
"""Stands in for the session's host where each program has a tab (apps.py), for apps.mjs: windows that can be started, looked at alone
and closed. A window is one colour; where it is pressed it gets a yellow square. What it is told goes to stdout.
With a second argument there is a program too that draws with the browser's GPU, in two windows, for apps_gpu.mjs."""
import array
import base64
import json
import mmap
import os
import socket
import struct
import sys
import tempfile
import threading
import time

HEADER = 4096
PROGRAMS = {'C:\\menu\\Notepad.lnk': ('记事本', 'C:\\Windows\\notepad.exe', 0x2040C0), 'C:\\menu\\File Explorer.lnk': ('File Explorer', '', 0x20A040),
            'C:\\menu\\Nothing.lnk': ('Nothing', 'C:\\nothing.exe', 0)}
if len(sys.argv) > 2:
    PROGRAMS['C:\\menu\\Painter.lnk'] = 'Painter', 'C:\\painter.exe', 0xFF000000  # all of it is seen through
# Two JPEGs of 64x36: an orange one and a blue one.
PAPERS = (('/9j/4AAQSkZJRgABAQAAAQABAAD/2wBDAA0JCgsKCA0LCgsODg0PEyAVExISEyccHhcgLikxMC4pLSwzOko+MzZGNywtQFdBRkxOUlNSMj5aYVpQYEpRUk//2wBDAQ4ODh'
          'MREyYVFSZPNS01T09PT09PT09PT09PT09PT09PT09PT09PT09PT09PT09PT09PT09PT09PT09PT09PT0//wAARCAAkAEADASIAAhEBAxEB/8QAHwAAAQUBAQEBAQEAAAAA'
          'AAAAAAECAwQFBgcICQoL/8QAtRAAAgEDAwIEAwUFBAQAAAF9AQIDAAQRBRIhMUEGE1FhByJxFDKBkaEII0KxwRVS0fAkM2JyggkKFhcYGRolJicoKSo0NTY3ODk6Q0RFRk'
          'dISUpTVFVWV1hZWmNkZWZnaGlqc3R1dnd4eXqDhIWGh4iJipKTlJWWl5iZmqKjpKWmp6ipqrKztLW2t7i5usLDxMXGx8jJytLT1NXW19jZ2uHi4+Tl5ufo6erx8vP09fb3'
          '+Pn6/8QAHwEAAwEBAQEBAQEBAQAAAAAAAAECAwQFBgcICQoL/8QAtREAAgECBAQDBAcFBAQAAQJ3AAECAxEEBSExBhJBUQdhcRMiMoEIFEKRobHBCSMzUvAVYnLRChYkNO'
          'El8RcYGRomJygpKjU2Nzg5OkNERUZHSElKU1RVVldYWVpjZGVmZ2hpanN0dXZ3eHl6goOEhYaHiImKkpOUlZaXmJmaoqOkpaanqKmqsrO0tba3uLm6wsPExcbHyMnK0tPU'
          '1dbX2Nna4uPk5ebn6Onq8vP09fb3+Pn6/9oADAMBAAIRAxEAPwDjkqZKhSpkrgkejEmSp0qBKvadCtzf20DkhZZVQkdcEgVizZaGlpehX2ox+bCipFziSQ4BI9O/9ODVm8'
          '8PX9lCZmEcqKCWMbE7R7ggfpXdIixoqIoVVGAoGAB6UtX7JNGH1mSZ5qlTJVjWII7bV7iKIYQMCB6ZAOB7c1XSuGas7HqU3zJM5NKmSoUqZK9GR5kSZKtW8rwTRzRNteNg'
          'ynGcEciqqVOlYyN4np2k6tbapArxMFlx88RPzL6/Uc9anvb63sITLcyBeCVXPzN7Ad+teYJU6UOs0iFhU3voXbu6e9vJblxgyNnHoOw/AYpEqFKmSuSTuehBWVkcmlTJRR'
          'XoyPLiTJU6UUVjI3iTJU6UUVjI3iTJUyUUVjI2if/Z'),
          ('/9j/4AAQSkZJRgABAQAAAQABAAD/2wBDAA0JCgsKCA0LCgsODg0PEyAVExISEyccHhcgLikxMC4pLSwzOko+MzZGNywtQFdBRkxOUlNSMj5aYVpQYEpRUk//2wBDAQ4ODh'
          'MREyYVFSZPNS01T09PT09PT09PT09PT09PT09PT09PT09PT09PT09PT09PT09PT09PT09PT09PT09PT0//wAARCAAkAEADASIAAhEBAxEB/8QAHwAAAQUBAQEBAQEAAAAA'
          'AAAAAAECAwQFBgcICQoL/8QAtRAAAgEDAwIEAwUFBAQAAAF9AQIDAAQRBRIhMUEGE1FhByJxFDKBkaEII0KxwRVS0fAkM2JyggkKFhcYGRolJicoKSo0NTY3ODk6Q0RFRk'
          'dISUpTVFVWV1hZWmNkZWZnaGlqc3R1dnd4eXqDhIWGh4iJipKTlJWWl5iZmqKjpKWmp6ipqrKztLW2t7i5usLDxMXGx8jJytLT1NXW19jZ2uHi4+Tl5ufo6erx8vP09fb3'
          '+Pn6/8QAHwEAAwEBAQEBAQEBAQAAAAAAAAECAwQFBgcICQoL/8QAtREAAgECBAQDBAcFBAQAAQJ3AAECAxEEBSExBhJBUQdhcRMiMoEIFEKRobHBCSMzUvAVYnLRChYkNO'
          'El8RcYGRomJygpKjU2Nzg5OkNERUZHSElKU1RVVldYWVpjZGVmZ2hpanN0dXZ3eHl6goOEhYaHiImKkpOUlZaXmJmaoqOkpaanqKmqsrO0tba3uLm6wsPExcbHyMnK0tPU'
          '1dbX2Nna4uPk5ebn6Onq8vP09fb3+Pn6/9oADAMBAAIRAxEAPwDglqRajWpFr1InIyQVItRirmmW6XWpWttIWCTTJGxXqASAcVunZXZDVzU0fw3qWrRedAiRwc4klbAYjs'
          'MZJ+uMcGrGo+FdU063Nw6xTRqCXMLE7B6kEA/lnoc16WiJHGscaqiKAFVRgADoAKWvK/tSqpXSVux1/VIWt1PG1qRav+IrWKz1+7ggG2MMGAwABuAbAx254qgtfR0ZqcVJ'
          'dTzJrlbRhrUi1GtSLXlROtkgqe2mkt5454W2yRMHQ4zgg5FQCpFrojqZs9e0XW7PWLZXgdUmxl4C3zJjr9RyOf68VPqWpWmmW5mu5VXglUz8z+yjv1FePLUi1xLKoOV+bT'
          't/wTf63JK1tS7qN6+o6hPeSDDStkD+6OgH4DAqJajWpFr26cVFJLZHDJtu7MNakWiivJidbJBUi0UV0RM2SLUi0UV0RM2SLUi0UV0RM2f/2Q=='))
listener = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
listener.bind('\0' + sys.argv[1])
listener.listen(9)
lock = threading.RLock()
windows, views, desks = {90: ('Windows', 'C:\\Windows\\explorer.exe', 0x404040)}, [], []  # by number: title, program, colour
count = 100


def tell(line, to=None):
    for c in [to] if to else list(desks):
        try:
            c.sendall(line.encode() + b'\n')
        except OSError:
            pass


def known(number, to=None):
    title, program, _ = windows[number]
    tell(f'l {number} 0\t{program}\t{title}', to)


def opened(title, program, colour):
    global count
    with lock:
        count += 1
        windows[count] = title, program, colour
        known(count)


def closed(number):
    with lock:
        if windows.pop(number, None):
            tell(f'- {number}')
            for v in views:
                if v.window == number:
                    tell('e', v.c)


def papered(blue):
    """The picture of the desktop is another one."""
    with tempfile.NamedTemporaryFile('wb', suffix='.jpg', delete=False) as f:
        f.write(base64.b64decode(PAPERS[blue]))
    tell(f's wallpaper {f.name}')


class Painter:
    """Draws with the GPU: the left of each window has one colour, the right another. In place of pntgpu, whose commands these are."""
    def __init__(self):
        self.windows, self.number, self.serial, self.half = [], 0, 0, {}
        threading.Thread(target=self.run, daemon=True).start()

    @staticmethod
    def command(what, *words):
        return struct.pack(f'<{len(words) + 2}I', what, 8 + 4 * len(words), *words)

    def json(self, what):
        s = json.dumps(what).encode()
        n = len(s)
        s += b'\0' * (-n % 4)
        return self.command(1, n, *struct.unpack(f'<{len(s) // 4}I', s))

    def send(self, *commands):
        self.serial += 1
        data = b''.join(commands) + self.command(26, self.serial, 0)
        self.c.sendall((struct.pack('>BB', 0x82, len(data)) if len(data) < 126 else struct.pack('>BBH', 0x82, 126, len(data))) + data)

    def message(self):
        def read(n):
            data = b''
            while len(data) < n:
                more = self.c.recv(n - len(data))
                if not more:
                    raise OSError
                data += more
            return data
        n = read(2)[1] & 127
        n = int.from_bytes(read(2 if n == 126 else 8), 'big') if n > 125 else n
        mask = read(4)
        return bytes(b ^ mask[i % 4] for i, b in enumerate(read(n)))

    def run(self):
        while True:
            try:
                self.c = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
                self.c.connect('\0' + sys.argv[1] + '.gpu')
                self.c.sendall(b'gpu\n')
                hello = self.message().decode()
                with lock:
                    self.number = int(hello.split('number ')[1].split('\n')[0])
                    print(f'drawn by {self.number}', flush=True)
                    for n in self.windows:
                        self.paint(n, (1, 0, 0, 1), True)
                        self.paint(n, (0, 0, 1, 1))
                    for v in views:
                        self.place(v)
                while True:
                    m = self.message()
                    if m[:4] == b'\4\0\0\0':
                        print('the GPU says: ' + m[8:].decode(), flush=True)
            except OSError:
                self.number = 0
                time.sleep(0.2)

    def paint(self, window, colour, whole=False):
        """One picture. What is not new in it is empty, as programs leave it."""
        if not self.number:
            return
        of, commands = window, []
        if whole:
            commands = [self.json({'k': 'texture', 'id': of, 'd': {'size': [600, 400], 'format': 'bgra8unorm', 'usage': 0x17}})]
        self.send(*commands, self.json({'k': 'clear', 'of': of, 'mip': 0, 'first': 0, 'count': 1, 'volume': False, 'format': 'bgra8unorm', 'color': colour}),
                  self.command(30, of, 0, 600, 400, window, self.serial + 1))
        tell(f'k {self.number} {window} {window} {self.serial} 600 400' + ('' if whole else ' 300 0 600 400'))

    def place(self, view):
        if view.window in self.windows and self.number:
            tell(f'b 0 {self.number} {view.window} 1 256 0 0 600 400 0 50 600 400 0 50 600 450', view.c)


painter = None


def icon(program):
    """Of 48 pixels, in the corner of a picture of 256, as the shell gives small ones."""
    with tempfile.NamedTemporaryFile('w', encoding='utf-8', suffix='.txt', delete=False) as f:
        f.write(program + '\t256 ' + ('c04020ff' * 48 + '00000000' * 208) * 48 + '00000000' * 256 * 208)
    tell(f's icon {f.name}')


def start(program):
    if program == 'wallpaper':
        return papered(False)
    if program == 'list':
        icon = '48 ' + 'c04020ff' * (48 * 48)
        with tempfile.NamedTemporaryFile('w', encoding='utf-8', suffix='.txt', delete=False) as f:
            for path, (name, target, _) in PROGRAMS.items():
                f.write(f'{path}\t{name}\t{target}\t{icon}\n')
        time.sleep(0.3)
        return tell(f's programs {f.name}')
    name, target, colour = PROGRAMS[program]
    time.sleep(0.5)
    if name == 'File Explorer':  # another window comes at the same time
        opened('Splash', 'C:\\Windows\\explorer.exe', 0x808080)
        time.sleep(1)
        opened('文档', 'C:\\Windows\\explorer.exe', colour)
        closed(count - 1)
    elif name == 'Painter':
        global painter
        painter = Painter()
        for n in 1, 2:
            opened(f'Painter {n}', target, colour)
            painter.windows.append(count)
    elif colour:
        opened('无标题 - 记事本', target, colour)


class Client:
    def __init__(self, c):
        self.c, self.window, self.frame = c, 0, None
        rest = b''
        while data := self.read():
            *lines, rest = (rest + data).split(b'\n')
            for line in lines:
                self.line(line.decode())
        with lock:
            for there in (views, desks):
                for one in (self, c):
                    if one in there:
                        there.remove(one)
            print(f'left {self.window}', flush=True)

    def read(self):
        try:
            return self.c.recv(65536)
        except OSError:
            return b''

    def picture(self, w, h):
        fd = os.memfd_create('view')
        os.ftruncate(fd, HEADER + w * h * 4)
        self.frame, self.size = mmap.mmap(fd, 0), (w, h)
        self.frame[:16] = struct.pack('<4s3I', b'PNTF', w, h, w * 4)
        self.frame[HEADER:] = windows.get(self.window, ('', '', 0))[2].to_bytes(4, 'little') * (w * h)
        self.c.sendmsg([f'f {w} {h} {w * 4} {HEADER}\n'.encode()], [(socket.SOL_SOCKET, socket.SCM_RIGHTS, array.array('i', [fd]))])
        os.close(fd)
        tell(f'd 0 0 {w} {h}', self.c)

    def line(self, line):
        print(f'{self.window}: {line}', flush=True)
        kind, _, rest = line.partition(' ')
        with lock:
            if kind == 'z':
                self.picture(640, 480)
                desks.append(self.c)
                for n in windows:
                    known(n, self.c)
                tell(f'n {len(windows)}\nh 1', self.c)
            elif kind == 'v':
                self.window, w, h = map(int, rest.split()[:3])
                if self.window not in windows:
                    return tell('e', self.c)
                if self not in views:
                    views.append(self)
                self.picture(w, h)
                if painter:
                    painter.place(self)
            elif kind == 'o' and int(rest) in windows:
                tell(f'o {rest} 2 ' + 'ff0040c0' * 4, self.c)
            elif kind == 'x':
                closed(int(rest))
            elif kind == 'm' and rest.endswith(' 1'):
                x, y = map(int, rest.split()[:2])
                w, h = self.size
                for row in range(max(0, y - 10), min(h, y + 10)):
                    at = HEADER + (row * w + x - 10) * 4
                    self.frame[at:at + 80] = (0xFFFF00).to_bytes(4, 'little') * 20
                tell(f'd {x - 10} {y - 10} 20 20', self.c)
            elif line == 'k 113 1':  # F2: the title changes
                windows[self.window] = '笔记.txt - 记事本', *windows[self.window][1:]
                known(self.window)
            elif line == 'k 118 1':  # F7: it draws again
                painter.paint(self.window, (0, 1, 0, 1))
            elif line == 'k 119 1':  # F8: as it was
                painter.paint(self.window, (0, 0, 1, 1))
            elif line == 'k 114 1':  # F3: it opens another window, some time later
                threading.Timer(0.2, opened, ('第二个窗口', 'C:\\Windows\\notepad.exe', 0xA02080)).start()
            elif line == 'k 115 1':  # F4: it closes
                closed(self.window)
            elif line == 'k 117 1':  # F6: another wallpaper
                papered(True)
            elif line == 'k 116 1':  # F5: it is minimized
                tell('m', self.c)
        if line.startswith('r\tpntshell.exe\ticon\t'):
            icon(line.split('\t')[-1])
        elif line.startswith('r\t'):
            threading.Thread(target=start, args=(line.split('\t')[-1],), daemon=True).start()


while True:
    threading.Thread(target=Client, args=(listener.accept()[0],), daemon=True).start()
