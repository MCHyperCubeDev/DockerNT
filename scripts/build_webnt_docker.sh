#!/usr/bin/env bash
# Build a runtime image exclusively from WebNT's own source/binaries.
# Does NOT copy or distribute the Windows root or installation image.
set -euo pipefail
cd "$(dirname "$0")/.."
tag="${1:-webnt:local}"
ctx="$(mktemp -d)"
trap 'rm -rf "$ctx"' EXIT
mkdir -p "$ctx/build/linux-x64" "$ctx/build/guest/x64" "$ctx/scripts" "$ctx/web"
cp docker/Dockerfile "$ctx/Dockerfile"
cp docker/entrypoint.sh "$ctx/docker-entrypoint.sh"
cp build/linux-x64/{pocketnt,pntsound,pntsetup} "$ctx/build/linux-x64/"
cp build/guest/x64/pntshell.exe "$ctx/build/guest/x64/"
cp build/guest/{pntaudio64.dll,pntd3d64.dll} "$ctx/build/guest/"
cp scripts/{install_x64.sh,run_desktop_x64.sh,test_x64_media.py,win11_x64_image.json,test_x64_windows.sh,test_x64_desktop.sh,desktop_picture.py,crashes_x64.sh} "$ctx/scripts/"
cp -r web/desktop "$ctx/web/"
docker build --platform linux/amd64 -t "$tag" "$ctx"
