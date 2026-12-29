#!/usr/bin/env python3
"""Fills a session with programs that wait, more than 64, and looks whether each of them runs.

    tests/x64/kernel/many.py KERNEL ROOT LOG [HOW MANY]
"""
import asyncio
import os
import re
import signal
import subprocess
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'web/desktop'))
from gateway import Session  # noqa: E402

kernel, root, log = sys.argv[1:4]
many = int((*sys.argv[4:], 100)[0])


async def main():
    Path(log).unlink(missing_ok=True)
    name = f'many{os.getpid()}'
    host = subprocess.Popen([kernel, '--root', root, '--log', log, '-v', '--no-console', '--session', name], stdin=subprocess.DEVNULL, start_new_session=True)
    try:
        for _ in range(50):
            time.sleep(0.1)
            try:
                session = Session(name)
                break
            except OSError:
                pass
        begin = time.monotonic()
        for _ in range(many):
            await session.send('r\tC:\\wait.exe')
        running = 0
        while running < many and time.monotonic() < begin + 30:
            await asyncio.sleep(0.5)
            running = len(re.findall(r'\[boot\] C:\\wait\.exe at', Path(log).read_text(errors='replace')))
        text = Path(log).read_text(errors='replace')
        bad = [line for line in text.splitlines() if re.search(r'too many processes|dead thread', line)]
        print(f'{running} of {many} programs run at once, after {time.monotonic() - begin:.1f} s', *bad[:20], sep='\n')
        return running == many and not bad
    finally:
        os.killpg(host.pid, signal.SIGKILL)  # the programs too


sys.exit(0 if asyncio.run(main()) else 1)
