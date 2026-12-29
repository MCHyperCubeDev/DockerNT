#!/usr/bin/env bash
# Runs the image webnt as a platform for images does: nothing but its name, 4 GB of memory, 1.25 processors, a storage of 15 GB
# that the image is in as well and that is root's for /data, a port and the settings,
# and an HTTPS proxy in front that asks for another host. Then it is deployed again, also as a user that is not root and may
# nothing. Needs nginx, openssl and, below build/browser-tool, playwright.
# With an older image as FIRST, that one installs Windows, and the second time this version comes to it. If that
# has no part for 32-bit programs, the page has to ask for it before there is a desktop.
#   [FIRST=IMAGE] tests/x64/cloud.sh OUT
set -euo pipefail
cd "$(dirname "$0")/../.."
out=$1
image=${FIRST:-webnt}
mkdir -p "$out"
folder=$(mktemp -d)
WEBNT_PASSWORD=$(openssl rand -hex 12)
DOCKERNT_PASSWORD=$WEBNT_PASSWORD
export WEBNT_PASSWORD DOCKERNT_PASSWORD  # the page is told the new name, and once the old one; choose.py and windows.mjs read the old
trap 'docker logs cloud 2>&1 | tail -40; docker rm -f cloud >/dev/null; sudo nginx -c "$folder/nginx.conf" -s stop; sudo umount "$folder/data"' EXIT

deploy() {  # options of docker
    docker rm -f cloud >/dev/null 2>&1 || true
    docker run -d --name cloud -p 127.0.0.1:9000:3000 --memory 4g --memory-swap 4g --cpus 1.25 -e PORT=3000 -e DOCKERNT_PASSWORD "$@" "$image"
    for _ in $(seq 60); do curl -sfo /dev/null http://127.0.0.1:9000/ && return; sleep 1; done
    echo "nobody answers"
    return 1
}
in_browser() { node tests/x64/desktop/windows.mjs https://localhost:8443/ "$out" build/browser-tool; }

openssl req -x509 -newkey rsa:2048 -nodes -days 2 -subj /CN=localhost -keyout "$folder/key.pem" -out "$folder/cert.pem" 2>/dev/null
cat > "$folder/nginx.conf" <<N
error_log $folder/error.log;
pid $folder/nginx.pid;
events {}
http {
  access_log off;
  server {
    listen 127.0.0.1:8443 ssl;
    ssl_certificate $folder/cert.pem;
    ssl_certificate_key $folder/key.pem;
    location / {
      proxy_pass http://127.0.0.1:9000;
      proxy_http_version 1.1;
      proxy_set_header Host app.internal;
      proxy_set_header X-Forwarded-Host \$http_host;
      proxy_set_header X-Forwarded-Proto https;
      proxy_set_header Upgrade \$http_upgrade;
      proxy_set_header Connection "upgrade";
      proxy_read_timeout 1h;
    }
  }
}
N
sudo nginx -c "$folder/nginx.conf"

for easy in short 123456789012 aaaaaaaaaaaaaaaa; do
    docker run -d --name cloud -p 127.0.0.1:9000:8080 -e DOCKERNT_PASSWORD=$easy webnt >/dev/null
    sleep 3
    docker logs cloud 2>&1 | grep -q '^failed: DOCKERNT_PASSWORD is too easy' || { echo "the password $easy was taken"; exit 1; }
    for what in "" session state login; do
        [[ $(curl -s -o "$folder/said" -w '%{http_code}' "http://127.0.0.1:9000/$what") == 503 ]] || { echo "/$what answers with the password $easy"; exit 1; }
    done
    grep -q 'DOCKERNT_PASSWORD 太容易' "$folder/said" || { echo "the page does not say why"; exit 1; }
    docker rm -f cloud >/dev/null
done
docker run -d --name cloud webnt >/dev/null
sleep 5
docker logs cloud 2>&1 | grep -q '^The password of the page: ................' || { echo "no password in the log"; exit 1; }
docker logs cloud 2>&1 | grep -q '^Windows programs can run here' || { echo "the system was not checked"; exit 1; }
docker rm -f cloud >/dev/null
echo "ok      a password of one's own has to be long, and a made up one is in the log"

# A platform where Windows cannot run: nothing in the storage may. It has to say so before anything is downloaded.
docker run -d --name cloud --tmpfs /data:rw,noexec,mode=1777 --user 988:988 --read-only -p 127.0.0.1:9000:8080 -e WEBNT_PASSWORD webnt >/dev/null
sleep 5
docker logs cloud 2>&1 | grep '^missing files ' || { echo "what is missing is not in the log"; exit 1; }
[[ $(curl -s -o /dev/null -w '%{http_code}' http://127.0.0.1:9000/state) == 401 ]] || { echo "everybody can ask what is missing"; exit 1; }
echo "ok      what a system does not allow is in the log"

sudo mkdir "$folder/data"
truncate -s $((15000000000 - 2 * $(docker inspect -f '{{.Size}}' webnt))) "$folder/disk"
mkfs.ext4 -q -m 0 "$folder/disk"
sudo mount -o loop "$folder/disk" "$folder/data"  # root's
most() {  # bytes; the memory includes what Linux keeps of files and can give back
    echo "most processes and threads: $(docker exec cloud cat /sys/fs/cgroup/pids.peak || echo unknown), now $(docker exec cloud cat /sys/fs/cgroup/pids.current)"
    echo "most memory: $(docker exec cloud cat /sys/fs/cgroup/memory.peak 2>/dev/null || echo unknown), without files at the moment: $(docker exec cloud awk '$1 == "anon" || $1 == "shmem" { n += $2 } END { print n }' /sys/fs/cgroup/memory.stat)"
}
deploy -v "$folder/data:/data"
[[ $(docker exec cloud stat -c %u /proc/1) == 1000 ]] || { echo "it runs as root"; exit 1; }
(
    used=0
    while now=$(df -B1 --output=used "$folder/data" | tail -1); do
        ((now > used)) && used=$now && echo "$used" > "$out/most_storage"
        sleep 1
    done
) &
watching=$!
python3 tests/x64/choose.py http://127.0.0.1:9000 download "${2:-en-US}"
kill $watching
echo "most storage while it was installed: $(cat "$out/most_storage")"
most
if [[ $image == webnt ]]; then
    in_browser
    echo "ok      installed and shown, behind an HTTPS proxy"
else
    sleep 90  # its desktop starts, and makes accounts and caches of its own
    echo "ok      installed by $image"
    image=webnt
fi
most

deploy -v "$folder/data:/data" --user 1000:1000 --cap-drop ALL --security-opt no-new-privileges --read-only --tmpfs /tmp
if ! docker exec cloud /opt/webnt/entry.sh installed; then
    docker exec cloud /opt/webnt/entry.sh windows
    python3 tests/x64/choose.py http://127.0.0.1:9000 download "${2:-en-US}"
    docker exec cloud /opt/webnt/entry.sh installed
    echo "ok      what 32-bit programs need was asked for and added"
fi
for what in state session desktop.js sound.js gpu.js gpu/1; do
    [[ $(curl -s "http://127.0.0.1:9000/$what" -o /dev/null -w '%{http_code}') == 401 ]] || { echo "$what needs no password"; exit 1; }
done
in_browser
node tests/x64/desktop/edge.mjs https://localhost:8443/ "$out" build/browser-tool
most
sudo du -sm "$folder/data" | cut -f1 | sed 's/$/ MB of storage are used/'
echo "PASS: deployed twice${FIRST:+, first $FIRST}, Windows installed once"
