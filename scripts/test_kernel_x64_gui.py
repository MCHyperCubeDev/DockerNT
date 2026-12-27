#!/usr/bin/env python3
"""Run Microsoft's winver.exe through the native x64 kernel and inspect its real frame.

This deliberately has no synthetic or browser-generated drawing fallback.
The screenshot is only accepted when the guest's real Win32 window creation
and nonuniform compositor pixels are both observed. Windows binaries are never
exported; only diagnostics and (if obtained) a screen capture.
"""
import argparse
import os
from pathlib import Path
import re
import signal
import struct
import subprocess
import time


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
    for p in (frame, accepted):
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
                window = re.search(r"\[win32k\] window [a-f0-9]+ '[^']*About Windows[^']*'", text, re.I)
                if frame.is_file() and window:
                    data = frame.read_bytes()
                    if frame_is_drawn(data):
                        accepted.write_bytes(data)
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
