#!/usr/bin/env bash
# Runs the image webnt as a platform for images does: nothing but its name, a storage of 15 GB that is root's for /data, a port and the settings,
# and an HTTPS proxy in front that asks for another host. Then it is deployed again, also as a user that is not root and may
# nothing. Needs nginx, openssl and, below build/browser-tool, playwright.
#   tests/x64/cloud.sh OUT
set -euo pipefail
cd "$(dirname "$0")/../.."
out=$1
mkdir -p "$out"
folder=$(mktemp -d)
WEBNT_PASSWORD=$(openssl rand -hex 12)
export WEBNT_PASSWORD
trap 'docker logs cloud 2>&1 | tail -40; docker rm -f cloud >/dev/null; sudo nginx -c "$folder/nginx.conf" -s stop; sudo umount "$folder/data"' EXIT

deploy() {  # options of docker
    docker rm -f cloud >/dev/null 2>&1 || true
    docker run -d --name cloud -p 127.0.0.1:9000:3000 -e PORT=3000 -e WEBNT_PASSWORD "$@" webnt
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

! docker run --rm -e WEBNT_PASSWORD=short webnt || { echo "a short password was taken"; exit 1; }
docker run -d --name cloud webnt >/dev/null
sleep 5
docker logs cloud 2>&1 | grep -q '^The password of the page: ................' || { echo "no password in the log"; exit 1; }
echo "ok      a password of one's own has to be long, and a made up one is in the log"

sudo mkdir "$folder/data"
truncate -s 15000000000 "$folder/disk"
mkfs.ext4 -q -m 0 "$folder/disk"
sudo mount -o loop "$folder/disk" "$folder/data"  # root's
most() {  # bytes; the memory includes what Linux keeps of files and can give back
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
in_browser
most
echo "ok      installed and shown, behind an HTTPS proxy"

deploy -v "$folder/data:/data" --user 1000:1000 --cap-drop ALL --security-opt no-new-privileges
[[ $(curl -s http://127.0.0.1:9000/state -o /dev/null -w '%{http_code}') == 401 ]]
in_browser
sudo du -sm "$folder/data" | cut -f1 | sed 's/$/ MB of storage are used/'
echo "PASS: deployed twice, Windows installed once"
