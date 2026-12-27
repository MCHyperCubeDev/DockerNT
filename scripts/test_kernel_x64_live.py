#!/usr/bin/env python3
"""End-to-end browser input test: dismiss Microsoft's real winver using mouse."""
import os
from pathlib import Path
import re
import subprocess
import signal
import threading
import time

from test_kernel_x64_gui import frame_is_drawn,bmp_to_png
from webnt_live import make_server


def main():
    out=Path('build/kernel-x64/live-test')
    root=Path('build/kernel-x64/windows-test/full-root')
    kernel=Path('build/kernel-x64/pocketnt')
    out.mkdir(parents=True,exist_ok=True)
    frame=out/'frame.bmp'
    log=out/'winver.log'
    inputs=out/'input.txt'
    frame.unlink(missing_ok=True)
    inputs.write_text('')
    env=os.environ|{'POCKETNT_ROOT':str(root.resolve()),'POCKETNT_GPU':'0','TZ':'UTC',
                     'POCKETNT_SCREEN_SIZE':'1024x768','POCKETNT_SCREEN':str(frame.resolve()),
                     'POCKETNT_INPUT':str(inputs.resolve())}
    with log.open('wb') as fp:
        guest=subprocess.Popen([str(kernel.resolve()),'--root',str(root.resolve()),'--system','--no-console','-vv','winver.exe'],
                               env=env,stdout=fp,stderr=subprocess.STDOUT,start_new_session=True)
        try:
            deadline=time.monotonic()+30
            while time.monotonic()<deadline:
                text=log.read_text(encoding='utf-8',errors='replace')
                dialog=re.search(r"\[win32k\] window [a-f0-9]+ 'About (?:%s|Windows[^']*)' class '#32770' at (-?\d+),(-?\d+) (\d+)x(\d+)",text)
                button=re.search(r"\[win32k\] window [a-f0-9]+ 'OK' class 'Button' at (-?\d+),(-?\d+) (\d+)x(\d+)",text)
                if guest.poll() is not None:raise RuntimeError('winver exited before browser input')
                if frame.is_file() and dialog and button and 'NtUserWaitMessage(' in text:
                    data=frame.read_bytes()
                    if frame_is_drawn(data,tuple(map(int,dialog.groups()))):
                        (out/'native-before.png').write_bytes(bmp_to_png(data));break
                time.sleep(.2)
            else:raise RuntimeError('painted winver did not become ready')
            x,y,w,h=map(int,button.groups())
            with make_server(frame,inputs,0) as server:
                t=threading.Thread(target=server.serve_forever,daemon=True);t.start()
                try:
                    subprocess.run(['node','tests/x64/browser_live.mjs'],check=True,timeout=45,
                        env=os.environ|{'WEBNT_TEST_URL':f'http://127.0.0.1:{server.server_port}/',
                            'WEBNT_BUTTON_X':str(x+w//2),'WEBNT_BUTTON_Y':str(y+h//2)})
                    result=guest.wait(timeout=10)
                    if result!=0:raise RuntimeError(f'winver returned {result} after click')
                    print('PASS: real winver.exe exited successfully from browser mouse click',flush=True)
                finally:server.shutdown();t.join()
            if frame.is_file():
                data=frame.read_bytes()
                if frame_is_drawn(data):(out/'native-after.png').write_bytes(bmp_to_png(data))
        finally:
            if guest.poll() is None:
                os.killpg(guest.pid,signal.SIGTERM)
                try:guest.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    os.killpg(guest.pid,signal.SIGKILL);guest.wait(timeout=5)
            print('\n'.join(log.read_text(encoding='utf-8',errors='replace').splitlines()[-100:]),flush=True)

if __name__=='__main__':main()
