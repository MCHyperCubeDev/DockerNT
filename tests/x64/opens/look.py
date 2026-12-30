#!/usr/bin/env python3
"""[for now] What happens when a downloaded program is opened in Explorer: look.py SESSION DIR"""
import asyncio, base64, io, subprocess, sys
from pathlib import Path
root = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(root / 'scripts'))
from desktop_picture import Session, rows_of
from PIL import Image

name, dir, part = sys.argv[1], Path(sys.argv[2]), sys.argv[3]
downloads = dir / 'rootfs/Users/user/Downloads'
log = dir / 'out/desktop.log'
ZONE = '[ZoneTransfer]\r\nZoneId=3\r\nReferrerUrl=https://example.com/\r\nHostUrl=https://example.com/a.exe\r\n'


async def main():
    s = Session(name)
    await s.send('z 1280 800')

    async def follow():
        while (lines := await s.lines()) is not None:
            for line in lines:
                if line[:2] in ('l ', '- '):
                    print('   ', line, flush=True)
    asyncio.ensure_future(follow())

    async def picture(what):
        with s.still():
            image = Image.frombytes('RGB', (s.width, s.height), b''.join(rows_of(s)))
        out = io.BytesIO()
        image.save(out, 'JPEG', quality=60)
        (dir / f'out/{what}.jpg').write_bytes(out.getvalue())
        text = base64.b64encode(out.getvalue()).decode()
        print(f'[picture {what}]', *(text[i:i + 4000] for i in range(0, len(text), 4000)), f'[end of {what}]', sep='\n', flush=True)

    async def tree(what):
        at = log.stat().st_size
        await s.send('d ')
        await asyncio.sleep(1)
        with open(log, errors='replace') as f:
            f.seek(at)
            lines = [l.split('[tree]')[1].rstrip() for l in f if '[tree]' in l]
        shown, keep = [], False
        for l in lines:
            if not l.startswith('   '):  # a top-level one
                keep = ' hidden' not in l and 'Progman' not in l
            if keep and l.count('  ') < 9 and not l.startswith('     '):
                shown.append(l)
        print(f'-- windows, {what}', *shown[:90], sep='\n', flush=True)

    def sh(*c):
        c = ('sh', '-c', 'ps -eo pid,stat,etimes,comm,args --sort=pid | grep [p]ocketnt') if c[0] == 'ps' else c
        print(subprocess.run(c, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, cwd=root).stdout[-14000:], flush=True)

    async def key(vk, *mods):
        for m in mods:
            await s.send(f'k {m} 1')
        await s.send(f'k {vk} 1')
        await s.send(f'k {vk} 0')
        for m in reversed(mods):
            await s.send(f'k {m} 0')

    await asyncio.sleep(25)
    if part == 'chrome':
        mark = log.stat().st_size
        await s.send('r\tC:\\Users\\user\\Downloads\\ChromeSetup.exe')
        for i, seconds in enumerate((20, 40, 60, 120)):
            await asyncio.sleep(seconds)
            await picture(f'direct-{i}')
            await tree('direct')
            sh('ps', '-eo', 'pid,ppid,stat,etimes,comm,args', '--sort=pid')
        with open(log, errors='replace') as f:
            f.seek(mark)
            text = [l for l in f if '[tree]' not in l]
            print(f'-- log, {len(text)} lines', *(l.rstrip()[:260] for l in text[-400:]), sep='\n', flush=True)
        for f in (dir / 'rootfs').rglob('updater.log'):
            print('--', f, f.read_text(errors='replace')[-12000:], sep='\n', flush=True)
        for program in ('ChromeSetup.exe', 'updater.exe', 'setup.exe', 'consent.exe', 'chrome.exe'):
            sh('sudo', './scripts/stuck_x64.sh', program)
        for program in ('ChromeSetup.exe', 'updater.exe', 'setup.exe', 'chrome.exe'):
            await s.send(f'r\ttaskkill.exe\t/f\t/im\t{program}')
        await asyncio.sleep(8)

    async def folder(exe):
        (downloads / f'{exe}:Zone.Identifier').write_bytes(ZONE.encode())
        await s.send('r\texplorer.exe\t/select,C:\\Users\\user\\Downloads\\' + exe)
        await asyncio.sleep(14)

    for way, args in {'value': ('HKLM\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Explorer', '/v', 'SmartScreenEnabled', '/t', 'REG_SZ', '/d', 'Off'),
                      'policy': ('HKLM\\SOFTWARE\\Policies\\Microsoft\\Windows\\System', '/v', 'EnableSmartScreen', '/t', 'REG_DWORD', '/d', '0')}.items():
        await s.send('\t'.join(('r', 'reg.exe', 'add', *args, '/f')))
        await asyncio.sleep(4)
        for exe in ('zoned.exe', 'zadmin.exe', 'real.exe'):
            print(f'\n======== {way} {exe}', flush=True)
            await folder(exe)
            await key(13)
            await asyncio.sleep(12)
            await picture(f'{way}-{exe}-1-asked')
            await tree('asked')
            await key(27)
            await asyncio.sleep(4)
            await picture(f'{way}-{exe}-2-refused')
            await key(13)
            await asyncio.sleep(8)
            await key(82, 18)  # Alt+R: Run
            await asyncio.sleep(8)
            await picture(f'{way}-{exe}-3-run')
            await tree('run')
            for program in ('smartscreen.exe', exe, 'explorer.exe'):
                await s.send(f'r\ttaskkill.exe\t/f\t/im\t{program}')
            await asyncio.sleep(5)

asyncio.run(main())
