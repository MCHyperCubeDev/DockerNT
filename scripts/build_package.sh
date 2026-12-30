#!/usr/bin/env bash
# Builds the container image webnt, and build/package/dockernt-VERSION-x64.zip: the image, the same programs to run without Docker (app/),
# and the scripts that start them on Linux and Windows.
# Needs what build_kernel_x64.sh, build_shell.sh and build_pages.sh need, Go, docker and zip.
set -euo pipefail
cd "$(dirname "$0")/.."
[[ $(getconf GNU_LIBC_VERSION) == 'glibc 2.39' ]] || { echo "build this on Ubuntu 24.04, which the image is made of" >&2; exit 1; }
if [[ ${1:-} != --packed-only ]]; then
    ./scripts/build_kernel_x64.sh
    ./scripts/build_shell.sh x86_64
    ./scripts/build_driver.sh
    ./scripts/build_udp.sh
    ./scripts/build_pages.sh
    ./scripts/fetch_regions.sh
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
strip -o "$app/pntpicture" build/linux-x64/pntpicture
strip -o "$app/pntopus" build/linux-x64/pntopus
cp build/linux-x64/pntudp build/linux-x64/LICENSES-pntudp.txt "$app/"
cp build/guest/x64/pntshell.exe launch/entry.sh launch/fetch.py launch/public.py LICENSE ADDITIONAL-TERMS.md scripts/win11_x64_image*.json "$app/"
cp build/guest/pntaudio64.dll "$app/pntaudio.dll"
cp build/guest/pntd3d64.dll "$app/pntd3d.dll"
cp build/guest/pntsxs64.dll "$app/pntsxs.dll"
cp build/guest/pntui64.dll "$app/pntui.dll"
cp build/guest/pntaudio32.dll build/guest/pntd3d32.dll build/guest/pntsxs32.dll build/guest/pntui32.dll "$app/"  # for 32-bit programs
cp scripts/run_desktop_x64.sh "$app/scripts/"
cp -r web/desktop "$app/web/"
rm -rf "$app/web/desktop/__pycache__"
cat /usr/share/doc/libjpeg-turbo8-dev/copyright /usr/share/doc/libdeflate-dev/copyright > "$app/LICENSES-pntpicture.txt"
cp /usr/share/doc/libopus-dev/copyright "$app/LICENSES-pntopus.txt"
revision=$(git rev-parse HEAD) version=$(cat VERSION)
cat > "$app/SOURCE.txt" <<END
dockerNT $version is under the GNU General Public License, version 3: see LICENSE.
The source of these programs: https://github.com/MCHyperCubeDev/DockerNT/tree/$revision
Of others, in the pages: web/desktop/ui/LICENSES.txt; in pntpicture: LICENSES-pntpicture.txt; in pntopus: LICENSES-pntopus.txt; in pntudp: LICENSES-pntudp.txt; where internet addresses are, from ip2region: web/desktop/regions/LICENSE.md. It is based in part on the work of
the Independent JPEG Group.
END
# shellcheck disable=SC2086  # options for docker, such as a proxy
docker build ${DOCKER_BUILD_OPTIONS:-} --build-arg REVISION="$revision" --build-arg VERSION="$version" -t webnt "$out/context"
mkdir "$out/dockernt"
docker save webnt | python3 scripts/check_image.py "$app"
docker save webnt | gzip -9 > "$out/dockernt/webnt-image.tar.gz"
cp -r "$app" "$out/dockernt/app"
cp launch/dockernt.cmd launch/dockernt.ps1 launch/dockernt.sh launch/README.txt LICENSE "$out/dockernt/"
(cd "$out" && zip -qr "dockernt-$version-x64.zip" dockernt)
ls -l "$out/dockernt" "$out/dockernt-$version-x64.zip"
