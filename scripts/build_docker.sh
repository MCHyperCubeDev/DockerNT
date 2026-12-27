#!/usr/bin/env bash
# Builds the container image webnt, and build/docker/webnt-docker.zip: the image with the scripts that start it on Windows.
# Needs what build_kernel_x64.sh and build_shell.sh need, docker and zip.
set -euo pipefail
cd "$(dirname "$0")/.."
[[ $(getconf GNU_LIBC_VERSION) == 'glibc 2.39' ]] || { echo "build this on Ubuntu 24.04, which the image is made of" >&2; exit 1; }
if [[ ${1:-} != --packed-only ]]; then
    ./scripts/build_kernel_x64.sh
    ./scripts/build_shell.sh x86_64
    ./scripts/build_driver.sh
fi
out=build/docker
rm -rf "$out"
app=$out/context/webnt
mkdir -p "$app/scripts" "$app/web"
cp docker/Dockerfile "$out/context/"
strip -o "$app/pocketnt" build/linux-x64/pocketnt
strip -o "$app/pntsetup" build/linux-x64/pntsetup
cp build/guest/x64/pntshell.exe docker/entry.sh docker/fetch.py LICENSE scripts/win11_x64_image*.json "$app/"
cp build/guest/pntaudio64.dll "$app/pntaudio.dll"
cp build/guest/pntd3d64.dll "$app/pntd3d.dll"
cp scripts/run_desktop_x64.sh "$app/scripts/"
cp -r web/desktop "$app/web/"
rm -rf "$app/web/desktop/__pycache__"
# shellcheck disable=SC2086  # options for docker, such as a proxy
docker build ${DOCKER_BUILD_OPTIONS:-} -t webnt "$out/context"
mkdir "$out/webnt"
docker save webnt | gzip -9 > "$out/webnt/webnt-image.tar.gz"
cp docker/webnt.cmd docker/webnt.ps1 docker/webnt.sh LICENSE "$out/webnt/"
(cd "$out" && zip -qr webnt-docker.zip webnt)
ls -l "$out/webnt" "$out/webnt-docker.zip"
