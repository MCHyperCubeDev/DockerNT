#!/usr/bin/env bash
# What the container does. /data is a volume: the root filesystem, the password of the page and the logs.
#   run                shows the desktop at port 8080
#   local LANGUAGE     makes the root from the Windows below /host (setup/live.hpp)
#   download LANGUAGE  makes it from the image Microsoft offers for download
#   image              makes it from the ISO, ESD or WIM file /image
#   installed          whether there is a root
# A root that is there is replaced when the new one is complete.
set -euo pipefail
here=/opt/webnt root=/data/rootfs log=/data/install.txt

progress() {  # shows the lines pntsetup and fetch.py write
    tee -a "$log" | awk '
        $1 == "total" { total = $2; step = 0; printf "%d MB\n", total / 1e6; fflush(); next }
        $1 == "done" { if (total && int($2 * 20 / total) > step) { step = int($2 * 20 / total); printf "%3d %%\n", step * 5; fflush() }; next }
        $1 == "skipped" { if (++n <= 5) print; next }
        $1 == "ok" { next }
        { print; fflush() }
        END { if (n) printf "%d skipped, listed in /data/install.txt\n", n }'
}

from_image() {  # FILE
    local list edition
    list=$("$here/pntsetup" list "$1") || { echo "${list#error }" >&2; exit 1; }
    edition=$(awk -F'\t' '$2 == "Professional" && $5 == "9" && $7 == "Client" && !n++ { print $1 }' <<< "$list")
    [[ -n $edition ]] || { echo "The image has no Windows Pro for x64." >&2; exit 1; }
    "$here/pntsetup" install "$1" "$edition" /data/new | progress
}

command=${1:-run}
case $command in
installed)
    [[ -d $root ]]
    ;;
local | download | image)
    : > "$log"
    rm -rf /data/new
    mkdir /data/new
    case $command in
    local) "$here/pntsetup" live /host "${2:-en-US}" /data/new | progress ;;
    image) from_image /image ;;
    download)
        python3 "$here/fetch.py" "${2:-en-US}" /data/windows.esd | progress
        from_image /data/windows.esd
        rm /data/windows.esd
        ;;
    esac
    rm -rf /data/old
    if [[ -d $root ]]; then mv "$root" /data/old; fi
    mv /data/new "$root"
    rm -rf /data/old /data/rootfs.images  # what the kernel prepared of the old one's DLLs
    du -sm "$root" | awk '{ print "Windows takes " $1 " MB" }'
    ;;
run)
    [[ -d $root ]] || { echo "There is no Windows yet." >&2; exit 1; }
    system=$root/Windows/System32
    cp "$here/pntshell.exe" "$here/pntaudio.dll" "$here/pntd3d.dll" "$system/"  # those of this version
    ln -sfn "$here/pocketnt" /data/pocketnt
    if [[ ! -s /data/password ]]; then
        (umask 077; python3 -c 'import secrets; print(secrets.token_urlsafe(12))' > /data/password)
    fi
    WEBNT_PASSWORD=$(cat /data/password)
    export WEBNT_PASSWORD WEBNT_SESSION=webnt
    set -m  # the desktop and all it starts are a group of their own, which docker stop ends
    "$here/scripts/run_desktop_x64.sh" /data --container --port 8080 &
    desktop=$!
    trap 'kill -TERM -- -$desktop 2>/dev/null || true' TERM INT
    wait $desktop || true
    ;;
*)
    echo "usage: run | local LANGUAGE | download LANGUAGE | image | installed" >&2
    exit 2
    ;;
esac
