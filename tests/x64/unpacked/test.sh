#!/usr/bin/env bash
# Runs the image webnt as platforms do that unpack it into a container of theirs, where they are not root: the paths and, for
# an image without a USER, the user 0 are only made up (here by proot). Needs docker, proot and gcc.
#   tests/x64/unpacked/test.sh [OUT]     with OUT, a folder for pictures, Windows is downloaded, installed and shown there too; that
#                                        needs build/browser-tool with playwright and 15 GB
set -euo pipefail
out=${1:-}
WEBNT_PASSWORD=$(openssl rand -hex 12)
export WEBNT_PASSWORD
here=$(cd "$(dirname "$0")" && pwd)
folder=$(mktemp -d)
chmod 755 "$folder"
trap 'docker logs unpacked 2>&1 | tail -20; docker rm -f unpacked >/dev/null 2>&1; docker run --rm -v "$folder:/f" ubuntu:24.04 find /f -mindepth 1 -delete; rmdir "$folder"' EXIT
gcc -static -O1 -Wall -Wextra -o "$folder/older_linux" "$here/older_linux.c"
cp "$(command -v proot)" "$(ldconfig -p | awk '/libtalloc.so.2 .*x86-64/ { print $NF; exit }')" "$folder/"
image=$(docker create webnt)
docker export "$image" > "$folder/image.tar"
docker rm "$image" >/dev/null
docker run --rm -v "$folder:/f" ubuntu:24.04 sh -c 'mkdir /f/image /f/data && tar -C /f/image -xf /f/image.tar && rm /f/image.tar && chown -R 988:988 /f/*'

for as in "" "-0"; do
    docker rm -f unpacked >/dev/null 2>&1 || true
    # shellcheck disable=SC2086
    docker run -d --name unpacked --user 988:988 --read-only --tmpfs /tmp:rw,exec,nosuid,size=100M --cap-drop ALL --security-opt no-new-privileges \
        -p 127.0.0.1:9100:25565 -e PORT=25565 -e WEBNT_PASSWORD --memory 4g --memory-swap 4g --cpus 1.25 -e PROOT_TMP_DIR=/tmp -e LD_LIBRARY_PATH=/home/container \
        -v "$folder:/home/container" ubuntu:24.04 /home/container/older_linux /home/container/proot $as -r /home/container/image -b /dev -b /proc -b /sys \
        -b /etc/resolv.conf -b /etc/hosts -b /home/container/data:/data -w / /usr/bin/env -u LD_LIBRARY_PATH /bin/bash /opt/webnt/entry.sh serve >/dev/null
    for _ in $(seq 40); do curl -sfo /dev/null http://127.0.0.1:9100/ && break; sleep 0.5; done
    curl -sfo /dev/null http://127.0.0.1:9100/ || { echo "FAIL: nobody answers"; exit 1; }
    docker logs unpacked 2>&1 | grep -q '^Windows programs can run here' || { echo "FAIL: programs cannot run"; exit 1; }
    echo "ok      unpacked, as $([[ $as ]] && echo "somebody who seems to be root" || echo "user 988")"
done
if [[ $out ]]; then
    mkdir -p "$out"
    SECONDS=0
    python3 "$here/../choose.py" http://127.0.0.1:9100 download
    echo "installed after $SECONDS s"
    node "$here/../desktop/windows.mjs" http://127.0.0.1:9100/ "$out" build/browser-tool || {
        docker exec unpacked grep -aE '\[session\]|pntshell' /home/container/data/out/desktop.log | tail -20 | cut -c1-250
        docker exec unpacked tail -40 /home/container/data/out/desktop.log | cut -c1-250
        exit 1
    }
    echo "ok      Windows installed and shown there, after $SECONDS s"
    docker restart unpacked >/dev/null  # with nothing open that would ask before Windows ends
    for _ in $(seq 40); do curl -sfo /dev/null http://127.0.0.1:9100/ && break; sleep 0.5; done
    node "$here/../desktop/restart.mjs" http://127.0.0.1:9100/ build/browser-tool || {
        docker logs unpacked 2>&1 | tail -20
        docker exec unpacked grep -aE '\[session\]|\[system\]|pntshell' /home/container/data/out/desktop.log | tail -20 | cut -c1-250
        exit 1
    }
fi
echo "PASS: the image unpacked on a platform without root"
