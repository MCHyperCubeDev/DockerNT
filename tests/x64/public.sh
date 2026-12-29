#!/usr/bin/env bash
# A public desktop (launch/public.py) with the real Windows, in the image webnt, on what a small platform has: a visitor changes, deletes
# and adds files and settings, and leaves. Afterwards every file has to be what it was. Needs docker, python3 and proot.
#   tests/x64/public.sh OUT
set -euo pipefail
cd "$(dirname "$0")/../.."
out=$1 url=http://127.0.0.1:9000 data=webnt-public
mkdir -p "$out"
WEBNT_PASSWORD=$(openssl rand -hex 12)
export WEBNT_PASSWORD
trap 'docker logs public 2>&1 | tail -40; docker exec public tail -25 /data/out/desktop.log | cut -c1-250 || true; docker cp -q public:/data/out/desktop.log "$out/" || true; docker rm -f public >/dev/null; docker volume rm $data >/dev/null' EXIT
docker volume create $data >/dev/null

begin() {
    docker rm -f public >/dev/null 2>&1 || true
    docker run -d --name public -p 127.0.0.1:9000:8080 --memory 4g --memory-swap 4g --cpus 1.25 -v $data:/data -e WEBNT_PASSWORD \
        -e DOCKERNT_PUBLIC=1 -e DOCKERNT_PUBLIC_MINUTES=0.5 -e DOCKERNT_NO_PASSWORD=1 webnt >/dev/null
}
status() { curl -s -o /dev/null -w '%{http_code}' $url/state || true; }
until_it_is() { for _ in $(seq 600); do [[ $(status) != "$1" ]] || return 0; sleep 0.5; done; echo "FAIL: the page does not answer $1"; exit 1; }
picture() {
    docker cp -q scripts/desktop_picture.py public:/opt/webnt/scripts/
    docker exec --user 1000 public python3 /opt/webnt/scripts/desktop_picture.py webnt "/tmp/$1.png" --wait 150 --settle 0
    docker cp -q "public:/tmp/$1.png" "$out/"
}
now() { date +%s.%N; }
since() { python3 -c 'import sys; print(f"{float(sys.argv[2]) - float(sys.argv[1]):.1f} s")' "$1" "$(now)"; }
# Nothing runs. Whatever was done is undone, and all there is goes into a list.
everything() {
    docker stop -t 30 public >/dev/null
    docker run --rm -v $data:/data --user 1000:1000 --entrypoint python3 webnt /opt/webnt/public.py restore /data/rootfs
    docker run --rm -i -v $data:/data --user 1000:1000 --entrypoint python3 webnt - > "$1" <<'P'
import hashlib, os
for at, dirs, files in os.walk('/data/rootfs'):
    dirs.sort()
    for name in sorted([*dirs, *files]):
        p = os.path.join(at, name)
        s = os.lstat(p)
        link = os.path.islink(p)
        what = os.readlink(p) if link else hashlib.file_digest(open(p, 'rb'), 'sha256').hexdigest() if name in files else 'folder'
        more = [] if link else [(n, os.getxattr(p, n).hex()) for n in sorted(os.listxattr(p)) if n.startswith('user.')]
        print(ascii(p), oct(s.st_mode), 0 if link else s.st_mtime_ns, what, more)
P
    wc -l "$1"
}

begin
until_it_is 401
echo "ok      the setup needs the password"
python3 tests/x64/choose.py $url download en-US
[[ $(status) == 200 ]] || { echo "FAIL: the desktop needs a password"; exit 1; }
echo "ok      the desktop needs none"
picture first
everything "$out/before.txt"

at=$(now)
begin
until_it_is 200
echo "the container started again: the page is there after $(since "$at")"
picture again
echo "and the desktop after $(since "$at")"

cat > "$out/visitor.cmd" <<'V'
echo visitor>>C:\Windows\System32\drivers\etc\hosts
echo visitor>C:\Users\user\Desktop\mine.txt
del C:\Windows\win.ini
ren C:\Windows\System32\drivers\etc\services services.old
rmdir /s /q C:\Windows\Web\Screen
copy C:\Windows\System32\notepad.exe C:\Windows\System32\drivers\etc\networks
attrib +h C:\Windows\regedit.exe
reg add HKCU\Software\Visitor /v name /d visitor /f
reg add HKLM\SOFTWARE\Visitor /v name /d visitor /f
echo done>C:\Users\Public\done.txt
V
docker cp -q "$out/visitor.cmd" public:/data/rootfs/Users/Public/visitor.cmd
python3 - "$out" <<'P'
import asyncio, subprocess, sys, time
sys.path.insert(0, 'tests/x64')
from goes_back import page

def sh(*words):
    return subprocess.run(['docker', 'exec', '--user', '1000', 'public', *words], capture_output=True, text=True).stdout

def undone():
    return subprocess.run('docker logs public 2>&1 | grep -c "Windows is as it was"', shell=True, capture_output=True, text=True).stdout.strip()

async def main():
    status, reader, writer = await page(9000)
    assert status == 101, status
    reading = asyncio.ensure_future(reader.read())
    sh('python3', '-c', 'import sys, asyncio; sys.path.insert(0, "/opt/webnt/web/desktop")\nfrom gateway import Session\n'
       'asyncio.run(Session("webnt").send("r\\tcmd.exe\\t/c\\tC:\\\\Users\\\\Public\\\\visitor.cmd"))')
    for _ in range(60):
        await asyncio.sleep(1)
        if 'done' in sh('cat', '/data/rootfs/Users/Public/done.txt'):
            break
    else:
        sys.exit('FAIL: the visitor could not do it')
    print(sh('sh', '-c', 'cd /data/rootfs/Windows; ls -l win.ini Web System32/drivers/etc 2>&1; du -sm /data/rootfs.pristine/copies'))
    assert 'visitor' in sh('cat', '/data/rootfs/Windows/System32/drivers/etc/hosts')
    assert not sh('ls', '/data/rootfs/Windows/win.ini')
    # 40 s: the browser is there, and Windows stays. What answers a ping is a browser; this one only has 60 s.
    await asyncio.sleep(40)
    assert undone() == '0', 'FAIL: it went back while somebody was there'
    reading.cancel()
    writer.close()
    left = time.monotonic()
    while undone() != '1':
        await asyncio.sleep(0.2)
        assert time.monotonic() - left < 120, 'FAIL: it did not go back'
    print(f'ok      undone {time.monotonic() - left:.1f} s after the visitor has left, 30 s of which are waiting')
    assert not sh('ls', '/data/rootfs/Users/Public/done.txt')
asyncio.run(main())
P
at=$(now)
until_it_is 200
echo "the page is there again after $(since "$at")"
picture next
echo "and the desktop after $(since "$at")"
docker logs public 2>&1 | grep '^Public'
everything "$out/after.txt"
diff "$out/before.txt" "$out/after.txt" > "$out/different.txt" || { head -c 3000 "$out/different.txt"; echo "FAIL: not all is as it was"; exit 1; }
echo "ok      every file, attribute and time is as it was"
at=$(now)
sudo proot -0 python3 launch/public.py restore "$(docker volume inspect -f '{{.Mountpoint}}' $data)/rootfs"
echo "looking through all of it under proot, with all of this computer's processors: $(since "$at")"
echo "PASS: a public desktop with the real Windows"
