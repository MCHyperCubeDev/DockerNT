#!/usr/bin/env python3
"""Attempt real cmd.exe with the full PocketNT-derived native x64 kernel.
Use only verified Microsoft media and isolated test runners; never upload Windows files.
"""
import argparse
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

import test_x64_media as media


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--work',type=Path,default=Path('build/kernel-x64/windows-test'))
    parser.add_argument('--kernel',type=Path,default=Path('build/kernel-x64/pocketnt'))
    parser.add_argument('--setup',type=Path,default=Path('build/kernel-x64/pntsetup'))
    parser.add_argument('--log',type=Path,default=Path('build/kernel-x64/cmd-boot.log'))
    args=parser.parse_args()
    for f in (args.kernel,args.setup):
        if not f.is_file():raise SystemExit(f'build missing: {f}')
    spec=media.validate_spec(json.loads(media.MANIFEST.read_text(encoding='utf-8')))
    image=media.download(args.work,spec)
    print('PASS: verified Microsoft Windows 11 x64 ESD',flush=True)
    index=media.select_image(subprocess.check_output(['wimlib-imagex','info',str(image),'--xml']))
    print(f'Installing x64 Professional edition {index} using PocketNT pntsetup',flush=True)
    root=args.work/'full-root'
    subprocess.run([str(args.setup.resolve()),'install',str(image.resolve()),index,str(root.resolve()),'--arch','x64','--console'],check=True)
    # Don't cache or upload installation media or the resulting root filesystem.
    print('PASS: original PocketNT installer created x64 console root',flush=True)
    args.log.parent.mkdir(parents=True,exist_ok=True)
    env=os.environ|{'POCKETNT_GPU':'0','TZ':'UTC','POCKETNT_SCREEN':str((args.work/'screen.bmp').resolve())}
    cmd=[str(args.kernel.resolve()),'--root',str(root.resolve()),'--no-console','--system','-vv','cmd.exe','/c','ver']
    print('Attempting actual Microsoft cmd.exe /c ver',flush=True)
    with args.log.open('wb') as log:
        try:r=subprocess.run(cmd,env=env,stdout=log,stderr=subprocess.STDOUT,timeout=90)
        except subprocess.TimeoutExpired:raise SystemExit('Windows process did not exit within 90 seconds; inspect cmd-boot.log')
    out=args.log.read_text(encoding='utf-8',errors='replace')
    print('\n'.join(out.splitlines()[-100:]))
    if r.returncode!=0 or 'Microsoft Windows [Version' not in out:
        raise SystemExit(f'cmd.exe boot not verified (exit {r.returncode}); inspect cmd-boot.log')
    print(next(line for line in out.splitlines() if 'Microsoft Windows [Version' in line))
    print('PASS: genuine Microsoft cmd.exe /c ver completed natively')

if __name__=='__main__': main()
