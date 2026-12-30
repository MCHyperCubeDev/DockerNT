"""Like a program that draws with the browser's graphics card (driver/webgpu/link.cpp): messages that say which they are, once the page wants that.

    program.py NAME
"""
import socket
import struct
import sys
import threading
import time
import zlib

s = socket.socket(socket.AF_UNIX)
for _ in range(100):
    try:
        s.connect('\0' + sys.argv[1] + '.gpu')
        break
    except OSError:
        time.sleep(0.1)
s.sendall(b'gpu deflate\n')
loose = threading.Event()


def frame(data, packed=False):
    n = len(data)
    head = bytes([0x82, n]) if n < 126 else struct.pack('>BBH', 0x82, 126, n) if n < 65536 else struct.pack('>BBQ', 0x82, 127, n)
    s.sendall(head + data)


def listen():
    while head := s.recv(2, socket.MSG_WAITALL):
        n = head[1] & 127
        if n == 126:
            n, = struct.unpack('>H', s.recv(2, socket.MSG_WAITALL))
        mask = s.recv(4, socket.MSG_WAITALL)
        body = s.recv(n, socket.MSG_WAITALL) if n else b''
        if bytes(b ^ mask[i & 3] for i, b in enumerate(body)) == b'loose':
            loose.set()


threading.Thread(target=listen, daemon=True).start()
pack, begun = zlib.compressobj(1, zlib.DEFLATED, -15), None
for number in range(1 << 30):
    size = 4 + (number * 7919 % 60000 if number % 10 else number * 7919 % 300000)
    data = struct.pack('<I', number) + b''.join(bytes([number * 7 + i & 255]) * 32 for i in range((size + 27) // 32))[:size - 4]
    if begun is None and loose.is_set():
        begun = number
    if begun is None:
        frame(data)
    elif number % 3:
        body = pack.compress(data) + pack.flush(zlib.Z_SYNC_FLUSH)
        frame(struct.pack('<III', 0xFFFFFFFF, number - begun, len(data)) + body[:-4])
    else:
        frame(struct.pack('<III', 0xFFFFFFFF, number - begun, 0) + data)
    time.sleep(0.008)
