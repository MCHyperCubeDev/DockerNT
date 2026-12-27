#!/usr/bin/env bash
# Builds the container image webnt, and build/package/webnt-x64.zip: the image, the same programs to run without Docker (app/),
# and the scripts that start them on Linux and Windows.
# Needs what build_kernel_x64.sh, build_shell.sh and build_pages.sh need, docker and zip.
set -euo pipefail
cd "$(dirname "$0")/.."
[[ $(getconf GNU_LIBC_VERSION) == 'glibc 2.39' ]] || { echo "build this on Ubuntu 24.04, which the image is made of" >&2; exit 1; }
if [[ ${1:-} != --packed-only ]]; then
    ./scripts/build_kernel_x64.sh
    ./scripts/build_shell.sh x86_64
    ./scripts/build_driver.sh
    ./scripts/build_pages.sh
fi
out=build/package
rm -rf "$out"
app=$out/context/webnt
mkdir -p "$app/scripts" "$app/web"
cp launch/Dockerfile "$out/context/"
strip -o "$app/pocketnt" build/linux-x64/pocketnt
strip -o "$app/pntsound" build/linux-x64/pntsound
strip -o "$app/pntsetup" build/linux-x64/pntsetup
strip -o "$app/pntgpu" build/linux-x64/pntgpu
cp build/guest/x64/pntshell.exe launch/entry.sh launch/fetch.py LICENSE scripts/win11_x64_image*.json "$app/"
cp build/guest/pntaudio64.dll "$app/pntaudio.dll"
cp build/guest/pntd3d64.dll "$app/pntd3d.dll"
cp scripts/run_desktop_x64.sh "$app/scripts/"
cp -r web/desktop "$app/web/"
rm -rf "$app/web/desktop/__pycache__"
revision=$(git rev-parse HEAD)
cat > "$app/SOURCE.txt" <<END
WebNT is under the GNU General Public License, version 3: see LICENSE.
The source of these programs: https://github.com/MCHyperCubeDev/WebNT/tree/$revision
Of others, in the pages: web/desktop/ui/LICENSES.txt
END
# shellcheck disable=SC2086  # options for docker, such as a proxy
docker build ${DOCKER_BUILD_OPTIONS:-} --build-arg REVISION="$revision" -t webnt "$out/context"
mkdir "$out/webnt"
docker save webnt | python3 scripts/check_image.py "$app"
docker save webnt | gzip -9 > "$out/webnt/webnt-image.tar.gz"
cp -r "$app" "$out/webnt/app"
cp launch/webnt.cmd launch/webnt.ps1 launch/webnt.sh launch/README.txt LICENSE "$out/webnt/"
(cd "$out" && zip -qr webnt-x64.zip webnt)
ls -l "$out/webnt" "$out/webnt-x64.zip"
