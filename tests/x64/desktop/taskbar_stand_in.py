#!/usr/bin/env python3
"""Stands in for the session's host and the shell, for taskbar.mjs: a desktop of any size with some windows, what the taskbar and
Start need to know of them, and what it is told, on stdout."""
import array
import mmap
import os
import re
import socket
import struct
import sys
import tempfile

HEADER = 4096
listener = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
listener.bind('\0' + sys.argv[1])
listener.listen(4)

# By number: title, program, colour, where it is, minimized. From the back to the front.
WINDOWS = {
    101: ['文档', 'C:\\Windows\\explorer.exe', 0xF3F3F3, (60, 60, 560, 400), 0],
    102: ['下载', 'C:\\Windows\\explorer.exe', 0xE0E8F0, (300, 110, 800, 480), 0],
    103: ['无标题 - 记事本', 'C:\\Windows\\notepad.exe', 0x2060C0, (420, 180, 900, 560), 0],
    104: ['画图', 'C:\\Windows\\mspaint.exe', 0x30A050, (100, 100, 500, 400), 1]}
PROGRAMS = ['Notepad', 'File Explorer', 'Paint', 'Calculator', 'Task Manager', 'Control Panel', 'Registry Editor', 'Command Prompt', 'Google Chrome',
            'Microsoft Edge', 'Character Map', 'Windows PowerShell', '写字板', 'Volume Mixer', 'Snipping Tool with a long name', 'Sticky Notes',
            'Settings', 'Event Viewer', 'Services', 'Device Manager']
TARGETS = {'File Explorer': 'C:\\Windows\\explorer.exe', 'Microsoft Edge': 'C:\\Program Files\\msedge.exe', 'Notepad': 'C:\\Windows\\notepad.exe', 'Paint': 'C:\\Windows\\mspaint.exe'}


def path_of(name):
    return f'C:\\ProgramData\\Start Menu\\{name}.lnk'


def icon(size, colour):
    """A round one, as BGRA."""
    r = size / 2
    return bytes(b for y in range(size) for x in range(size)
                 for b in ((*colour.to_bytes(3, 'little'), 255) if (x - r + .5) ** 2 + (y - r + .5) ** 2 < r * r else (0, 0, 0, 0)))


def colour_of(n):
    return (n * 0x9E3779B1 >> 4 & 0x7F7F7F) + 0x606060


def file(text):
    with tempfile.NamedTemporaryFile('w', encoding='utf-8', suffix='.txt', delete=False) as f:
        f.write(text)
    return f.name


class Desktop:
    def __init__(self, c):
        self.c, self.order, self.pins = c, list(WINDOWS), PROGRAMS[:14]
        self.windows = {n: list(w) for n, w in WINDOWS.items()}

    def tell(self, line):
        self.c.sendall(line.encode() + b'\n')

    def front(self):
        return next((n for n in reversed(self.order) if not self.windows[n][4]), 0)

    def size(self, w, h):
        self.w, self.h = w, h
        fd = os.memfd_create('frame')
        os.ftruncate(fd, HEADER + w * h * 4)
        self.frame = mmap.mmap(fd, 0)
        self.frame[:16] = struct.pack('<4s3I', b'PNTF', w, h, w * 4)
        self.c.sendmsg([f'f {w} {h} {w * 4} {HEADER}\n'.encode()], [(socket.SOL_SOCKET, socket.SCM_RIGHTS, array.array('i', [fd]))])
        os.close(fd)
        self.draw()

    def draw(self):
        w, h = self.w, self.h
        stripes = array.array('I', [(0x1040A0, 0xB03070, 0xE09020, 0x208070)[x // 90 % 4] for x in range(w + h)]).tobytes()
        rows = [bytearray(stripes[y * 4:(y + w) * 4]) for y in range(h)]
        plan = ''
        for n in self.order:
            _, _, colour, (l, t, r, b), minimized = self.windows[n]
            r, b = min(r, w), min(b, h if b > h else h - 48)
            if minimized or l >= r or t >= b:
                continue
            for y in range(t, b):
                rows[y][l * 4:r * 4] = (0xFFFFFF if y < t + 30 else colour).to_bytes(4, 'little') * (r - l)
            plan = f' {n} {l} {t} {r} {b} 0 0 0 0' + plan
        self.frame[HEADER:] = b''.join(rows)
        self.tell(f'W 1 0 0{plan}\nd 0 0 {w} {h}\nw {self.front()}')

    def known(self, n):
        title, program, _, _, minimized = self.windows[n]
        self.tell(f'l {n} {minimized}\t{program}\t{title}')

    def shell(self):
        tray = [('音量: 67%', 0xFFFFFF), ('网络\nInternet 访问', 0x60CDFF)]
        text = ''.join(f'pin\t{path_of(p)}\n' for p in self.pins)
        text += ''.join(f'tray\t{tip.splitlines()[0]}\t16 {icon(16, colour).hex()}\n' for tip, colour in tray)
        self.tell(f's shell {file(text + "unread" + chr(9) + "2" + chr(10))}')

    def line(self, line):
        kind, _, rest = line.partition(' ')
        if kind == 'z':
            first = not hasattr(self, 'frame')
            self.size(*map(int, rest.split()[:2]))
            if first:
                for n in self.windows:
                    self.known(n)
                self.tell('h 1')
        elif kind == 'o' and int(rest) in self.windows:
            pixels = icon(32, colour_of(sum(map(ord, self.windows[int(rest)][1]))))
            self.tell(f'o {rest} 32 ' + ''.join(pixels[i:i + 4][::-1].hex() for i in range(0, len(pixels), 4)))
        elif kind == 'O':
            n, w, h = map(int, rest.split())
            if n not in self.windows or self.windows[n][4]:
                return self.tell(f'O {n} 0 0')
            _, _, colour, (l, t, r, b), _ = self.windows[n]
            k = min(w / (r - l), h / (b - t), 1)
            w, h = round((r - l) * k), round((b - t) * k)
            # Colours that the page has not seen, so that a test knows whose picture it is: green is 0x77.
            self.tell(f'O {n} {w} {h} ' + ((colour & 0xFF00FF | 0x7700).to_bytes(4, 'little') * (w * h)).hex())
        elif kind == 'x':
            if self.windows.pop(int(rest), None):
                self.order.remove(int(rest))
                self.tell(f'- {rest}')
                self.draw()
        elif kind == 'U':
            self.command(*map(int, rest.split()))

    def command(self, what, number):
        if what == 1:
            text = ''.join(f'{path_of(p)}\t{p}\t{TARGETS.get(p, "")}\t32 {icon(32, colour_of(i + 7)).hex()}\n' for i, p in enumerate(PROGRAMS))
            self.tell(f's programs {file(text)}')
            self.shell()
        elif what in (2, 3) and number in self.windows:
            self.windows[number][4] = int(what == 3)
            self.order.remove(number)
            self.order.insert(len(self.order) if what == 2 else 0, number)
            self.known(number)
            self.draw()
        elif what in (11, 12):
            sys.path.insert(0, os.path.join(os.path.dirname(__file__), '../../../web/desktop'))
            from bar import number_of
            name = next(p for p in PROGRAMS if number_of(path_of(p)) == number)
            self.pins = [p for p in self.pins if p != name] + [name] * (what == 11)
            self.shell()

    def run(self):
        rest = b''
        while data := self.c.recv(4096):
            *lines, rest = (rest + data).split(b'\n')
            for line in lines:
                print(line.decode(), flush=True)
                self.line(line.decode())
                if line == b'k 121 0':  # F10: the Windows key was pressed in a program
                    self.tell('s menu 1')
                if line == b'k 122 0':  # F11: the one in front takes all of the screen
                    self.windows[self.front()][3] = 0, 0, self.w, self.h + 48
                    self.draw()


while True:
    try:
        Desktop(listener.accept()[0]).run()
    except OSError:
        pass
