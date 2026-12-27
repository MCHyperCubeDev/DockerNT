#!/usr/bin/env python3
"""Run Microsoft's winver.exe through the native x64 kernel and inspect its real frame.

This deliberately has no synthetic or browser-generated drawing fallback.
The screenshot is only accepted when the guest's real Win32 window creation
and nonuniform compositor pixels are both observed. Windows binaries are never
exported; only diagnostics and (if obtained) a screen capture.
"""
import argparse
import base64
import binascii
import os
from pathlib import Path
import re
import signal
import struct
import subprocess
import time
import zlib


def frame_is_drawn(data):
    if len(data) < 54 or data[:2] != b'BM':
        return False
    offset, header, width, height, planes, bpp = struct.unpack_from('<IIiiHH', data, 10)
    if header < 40 or not (640 <= width <= 7680 and 400 <= abs(height) <= 4320):
        return False
    if planes != 1 or bpp != 32 or len(data) != offset + width * abs(height) * 4:
        return False
    # Sample RGB, ignoring opacity. The empty desktop is not sufficient.
    pixels = data[offset:]
    colors = {pixels[i:i + 3] for i in range(0, len(pixels), 4 * 17)}
    return len(colors) >= 16



def bmp_to_png(data):
    """Lossless RGB capture of the compositor's BGRA pixels."""
    offset, _, width, height = struct.unpack_from('<IIii', data, 10)
    stride = width * 4
    rows = range(abs(height)) if height < 0 else range(height - 1, -1, -1)
    raw = bytearray()
    for row in rows:
        source = data[offset + row * stride:offset + (row + 1) * stride]
        rgb = bytearray(width * 3)
        rgb[0::3], rgb[1::3], rgb[2::3] = source[2::4], source[1::4], source[0::4]
        raw.extend(b'\0' + rgb)
    def chunk(tag, payload):
        return struct.pack('>I', len(payload)) + tag + payload + struct.pack('>I', binascii.crc32(tag + payload))
    return (b'\x89PNG\r\n\x1a\n'
            + chunk(b'IHDR', struct.pack('>IIBBBBB', width, abs(height), 8, 2, 0, 0, 0))
            + chunk(b'IDAT', zlib.compress(raw, 9)) + chunk(b'IEND', b''))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--root', type=Path, default=Path('build/kernel-x64/windows-test/full-root'))
    parser.add_argument('--kernel', type=Path, default=Path('build/kernel-x64/pocketnt'))
    parser.add_argument('--out', type=Path, default=Path('build/kernel-x64/gui-test'))
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    log = args.out / 'winver.log'
    frame = args.out / 'frame.bmp'
    accepted = args.out / 'winver.bmp'
    png = args.out / 'winver.png'
    for p in (frame, accepted, png):
        p.unlink(missing_ok=True)
    env = os.environ | {'POCKETNT_GPU': '0', 'TZ': 'UTC',
                        'POCKETNT_SCREEN': str(frame.resolve()), 'POCKETNT_SCREEN_SIZE': '1024x768'}
    cmd = [str(args.kernel.resolve()), '--root', str(args.root.resolve()),
           '--no-console', '--system', '-vv', 'winver.exe']
    print('Attempting genuine Microsoft winver.exe (Win32 GUI)', flush=True)
    with log.open('wb') as f:
        guest = subprocess.Popen(cmd, stdout=f, stderr=subprocess.STDOUT, env=env, start_new_session=True)
        try:
            deadline = time.monotonic() + 30
            while time.monotonic() < deadline:
                text = log.read_text(encoding='utf-8', errors='replace')
                # The real dialog resource initially has the template title
                # "About %s"; the application later fills in the product name.
                window = re.search(r"\[win32k\] window [a-f0-9]+ 'About (?:%s|Windows[^']*)' class '#32770'", text, re.I)
                button = re.search(r"\[win32k\] window [a-f0-9]+ 'OK' class 'Button'", text)
                painted = 'NtGdiExtTextOutW(' in text and 'NtUserEndPaint(' in text
                idle = 'NtUserWaitMessage(' in text
                if frame.is_file() and window and button and painted and idle and guest.poll() is None:
                    data = frame.read_bytes()
                    if frame_is_drawn(data):
                        accepted.write_bytes(data)
                        png.write_bytes(bmp_to_png(data))
                        # Keep a compact screenshot in the private CI log as an
                        # alternative to the binary artifact transfer.
                        encoded = base64.b64encode(png.read_bytes()).decode()
                        if len(encoded) <= 100000:
                            print('WINVER_PNG_BASE64=' + encoded, flush=True)
                        print(window.group(), flush=True)
                        print('PASS: actual Windows About dialog creation and nonuniform compositor frame', flush=True)
                        return
                if guest.poll() is not None:
                    break
                time.sleep(.2)
            print('GUI process result:', guest.poll(), flush=True)
            print('Window creation trace:', flush=True)
            print('\n'.join(line for line in text.splitlines() if '[win32k] window ' in line), flush=True)
            raise SystemExit('Win32 About dialog not verified; consult winver.log')
        finally:
            if guest.poll() is None:
                os.killpg(guest.pid, signal.SIGTERM)
                try:
                    guest.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    os.killpg(guest.pid, signal.SIGKILL)
                    guest.wait(timeout=5)
            print('\n'.join(log.read_text(encoding='utf-8', errors='replace').splitlines()[-70:]), flush=True)


if __name__ == '__main__':
    main()
