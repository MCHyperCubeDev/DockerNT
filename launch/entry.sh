#!/usr/bin/env bash
# Installs Windows and runs the desktop: what the container does, and what dockernt.sh starts where there is none. WEBNT_DATA is the
# folder for the root filesystem, the password of the page and the logs; in the container it is a volume, /data.
#   serve              what a platform that runs images needs: setup until there is a root, then run. Settings, all optional
#                      (for each WEBNT_NAME also DOCKERNT_NAME, which is what people are told):
#                      WEBNT_PASSWORD, or else one is made up and written to the log; PORT, 8080; WEBNT_DATA, /data
#   run                shows the desktop at port WEBNT_PORT, 8080 in the container
#   local LANGUAGE     makes the root from the Windows below WEBNT_HOST (setup/live.hpp)
#   download LANGUAGE  makes it from the image Microsoft offers for download
#   image              makes it from the ISO, ESD or WIM file WEBNT_IMAGE
#   setup              asks for one of these three in the browser, at the same port as run (web/desktop/setup.py)
#   edge               adds Edge to the root, from the Windows below WEBNT_HOST
#   x86                adds what 32-bit programs need to a root made before 1.1: from the Windows below WEBNT_HOST, the file WEBNT_IMAGE, or
#                      else Microsoft's download. "serve" does it when WEBNT_X86 is 1
#   installed          whether there is a root
# With WEBNT_RAW, for setup.py, the progress is written as it comes: "step NAME", "total N", "done N", "error TEXT".
# A root that is there is replaced when the new one is complete.
set -euo pipefail
for its in PASSWORD DATA GPU ADDRESS X86; do  # the settings had another name before 1.0, which stays good
    its_name=DOCKERNT_$its
    [[ ! ${!its_name:-} ]] || export "WEBNT_$its=${!its_name}"
done
# Some platforms only have their log to look at, and some lose what is written there: it always says that we were started and why
# we end, and so does start.txt in the data folder. Before anything else, and with nothing but the shell.
note() {
    echo "$1"
    { echo "$1" >> "${WEBNT_DATA:-/data}/start.txt"; } 2>/dev/null || true
}
if [[ ${1:-serve} == serve ]]; then
    { : > "${WEBNT_DATA:-/data}/start.txt"; } 2>/dev/null || true
    note "dockerNT starts as user $UID, port ${PORT:-8080}, data in ${WEBNT_DATA:-/data}"
fi
here=$(cd "$(dirname "$0")" && pwd)
data=${WEBNT_DATA:-/data}
root=$data/rootfs log=$data/install.txt

progress() {  # shows the lines pntsetup and fetch.py write
    if [[ ${WEBNT_RAW:-} ]]; then
        tee -a "$log"
        return
    fi
    tee -a "$log" | awk -v list="$log" '
        $1 == "total" { total = $2; step = 0; printf "%d MB\n", total / 1e6; fflush(); next }
        $1 == "done" { if (total && int($2 * 20 / total) > step) { step = int($2 * 20 / total); printf "%3d %%\n", step * 5; fflush() }; next }
        $1 == "skipped" { if (++n <= 5) print; next }
        $1 == "ok" || $1 == "step" { next }
        { print; fflush() }
        END { if (n) printf "%d skipped, listed in %s\n", n, list }'
}

# Before the port is opened: who may use the page, now and when this is started again.
secrets_of_page() {
    local name
    for name in password cookie; do
        [[ -s $data/$name ]] || (umask 077; python3 -c 'import secrets, sys; print(secrets.token_urlsafe(int(sys.argv[1])))' "$([[ $name == cookie ]] && echo 32 || echo 12)" > "$data/$name")
    done
    WEBNT_COOKIE=$(cat "$data/cookie")
    if [[ ${WEBNT_SERVED:-} && ${WEBNT_PASSWORD:-} ]]; then
        # Who logged in with another password has to do it again.
        WEBNT_COOKIE=$(sha256sum <<< "$WEBNT_COOKIE $WEBNT_PASSWORD" | cut -d' ' -f1)
    else
        WEBNT_PASSWORD=$(cat "$data/password")
    fi
    export WEBNT_PASSWORD WEBNT_COOKIE
    port=(--container --port 8080)
    if [[ ${WEBNT_SERVED:-} ]]; then port=(--container --port "${PORT:-8080}")
    elif [[ -n ${WEBNT_PORT:-} ]]; then port=(--port "$WEBNT_PORT"); fi
}

# Whether Windows programs can run here at all. To the log, and to the page of the setup.
look_at_system() {
    WEBNT_CHECK=$("$here/pocketnt" --check "$data" 2>&1) || true
    [[ $WEBNT_CHECK == *"ok "* ]] || WEBNT_CHECK="missing kernel $(tail -1 <<< "$WEBNT_CHECK")"
    export WEBNT_CHECK
    if grep -q '^missing' <<< "$WEBNT_CHECK"; then
        echo "failed: Windows programs cannot run here. This system does not allow what is missing:"
    else
        echo "Windows programs can run here."
    fi
    grep -v '^ok' <<< "$WEBNT_CHECK" || true
}

pro_edition() {  # FILE: sets edition
    local list
    list=$("$here/pntsetup" list "$1") || { echo "$list" | progress; exit 1; }
    edition=$(awk -F'\t' '$2 == "Professional" && $5 == "9" && $7 == "Client" && !n++ { print $1 }' <<< "$list")
    [[ -n $edition ]] || { echo "error The image has no Windows 11 Pro for x64." | progress; exit 1; }
}

from_image() {  # FILE
    echo "step install" | progress
    pro_edition "$1"
    "$here/pntsetup" install "$1" "$edition" "$data/new" --edge | progress
}

# For the log, and for the page: it stays there, since the log may not be shown and a platform would only start this again.
cannot_start() {  # ENGLISH CHINESE
    note "failed: $1"
    exec python3 "$here/web/desktop/notice.py" "${PORT:-8080}" "dockerNT cannot start. $1" "dockerNT 无法启动。$2"
}

command=${1:-serve}
case $command in
serve)
    set -E
    trap 'note "failed: line $LINENO of entry.sh ended with $?: $BASH_COMMAND"' ERR
    note "Made from $(sed -n 's|.*/tree/||p' "$here/SOURCE.txt")"
    # Who Linux says we are: a platform that is not root itself may only tell the image that it is.
    user=$(id -u)
    while read -r name value _; do [[ $name != Uid: ]] || user=$value; done < /proc/self/status || true
    if [[ $user == 0 ]]; then
        mkdir -p "$data"
        [[ $(stat -c %u "$data") == 1000 ]] || chown 1000:1000 "$data" || true
        rm -f "$data/start.txt"  # root's
        # Where that is not allowed we stay who we are: this is the platform's sandbox then.
        if setpriv --reuid 1000 --regid 1000 --clear-groups true 2>/dev/null && setpriv --reuid 1000 --regid 1000 --clear-groups test -w "$data"; then
            exec setpriv --reuid 1000 --regid 1000 --clear-groups --no-new-privs "$0" serve
        fi
    fi
    [[ -w $data ]] || cannot_start "$data cannot be written by user $(id -u). Mount the platform's storage there." "用户 $(id -u) 不能写入 $data，请把平台的存储挂载到那里。"
    # The page can be reached from everywhere, and one can try a password a second.
    if [[ ${WEBNT_PASSWORD:-} ]] && ! python3 -c 'import os; p = os.environ["WEBNT_PASSWORD"]; exit(len(p) < 12 or len(set(p)) < 6 or p.isdigit())'; then
        cannot_start "DOCKERNT_PASSWORD is too easy to guess. It has to have 12 characters or more, not only digits, and 6 different ones. Change it and deploy again." \
            "DOCKERNT_PASSWORD 太容易被猜到。它至少要有 12 个字符，不能全是数字，并且至少有 6 种不同的字符。请修改后重新部署。"
    fi
    export HOME=$data WEBNT_SERVED=1
    if [[ ! ${WEBNT_PASSWORD:-} ]]; then
        secrets_of_page
        echo "The password of the page: $WEBNT_PASSWORD"
        unset WEBNT_PASSWORD
    fi
    # A platform may start the new one before it ends the old one: two desktops must not write to the same Windows.
    exec 9> "$data/lock"
    taken=0
    flock -n -E 75 9 || taken=$?
    if ((taken == 75)); then
        echo "Another dockerNT uses this storage. Waiting until it ends."
        flock 9
    fi
    if [[ -d $root ]]; then
        look_at_system
        if [[ ${WEBNT_X86:-} == 1 && ! -f $root/Windows/SysWOW64/ntdll.dll && ! -f $data/x86-failed ]]; then
            python3 "$here/web/desktop/notice.py" "${PORT:-8080}" "dockerNT adds what 32-bit programs need. This takes about as long as the installation did. Load the page again later." \
                "dockerNT 正在补装 32 位程序需要的文件，用时和安装 Windows 差不多。请稍后刷新页面。" &
            page=$!
            trap 'kill $page 2>/dev/null; exit 143' TERM INT
            if ! "$0" x86; then
                touch "$data/x86-failed"  # a platform that starts this often must not download it each time
                note "failed: the part for 32-bit programs was not added, see install.txt. The desktop starts without it."
            fi
            kill $page 2>/dev/null || true
            wait $page 2>/dev/null || true
            trap - TERM INT
        fi
    else
        echo "There is no Windows yet: open the page and choose one."
        "$0" setup &
        page=$!
        trap 'kill $page 2>/dev/null; exit 143' TERM INT
        wait $page
        trap - TERM INT
    fi
    exec "$0" run
    ;;
installed)
    [[ -d $root ]]
    ;;
local | download | image)
    : > "$log"
    rm -rf "$data/new"
    mkdir "$data/new"
    case $command in
    local)
        echo "step copy" | progress
        "$here/pntsetup" live "${WEBNT_HOST:-/host}" "${2:-en-US}" "$data/new" | progress
        ;;
    image) from_image "${WEBNT_IMAGE:-/image}" ;;
    download)
        echo "step download" | progress
        python3 "$here/fetch.py" "${2:-en-US}" "$data/windows.esd" | progress
        from_image "$data/windows.esd"
        rm "$data/windows.esd"
        ;;
    esac
    rm -rf "$data/old"
    if [[ -d $root ]]; then mv "$root" "$data/old"; fi
    mv "$data/new" "$root"
    rm -rf "$data/old" "$data/rootfs.images"  # what the kernel prepared of the old one's DLLs
    du -sm "$root" | awk '{ print "Windows takes " $1 " MB" }'
    ;;
edge)
    [[ -d $root ]] || { echo "There is no Windows yet." >&2; exit 1; }
    from="${WEBNT_HOST:-/host}/Program Files (x86)/Microsoft/Edge/Application" to="$root/Program Files (x86)/Microsoft/Edge"
    [[ -f $from/msedge.exe ]] || { echo "This computer's Windows has no Edge." >&2; exit 1; }
    rm -rf "$to.new"
    mkdir -p "$to.new/Application"
    # Without the packed copy it keeps for repairs.
    tar -C "$from" --exclude='./*/Installer' -cf - . | tar -C "$to.new/Application" --no-same-permissions -xf -
    rm -rf "$to"
    mv "$to.new" "$to"
    ;;
x86)
    [[ -d $root ]] || { echo "There is no Windows yet." >&2; exit 1; }
    if [[ -f $root/Windows/SysWOW64/ntdll.dll ]]; then echo "32-bit programs can run already."; exit 0; fi
    : > "$log"
    language=en-US
    for its in "$root"/Windows/System32/??-*/user32.dll.mui; do  # that of the root; English is always there beside it
        its=$(basename "$(dirname "$its")")
        [[ $its == [eE][nN]-* ]] || language=$its
    done
    to=$data/x86
    rm -rf "$to"
    mkdir "$to"
    if [[ -d ${WEBNT_HOST:-/host}/Windows ]]; then
        "$here/pntsetup" live-x86 "${WEBNT_HOST:-/host}" "$language" "$to" "$root" | progress
    else
        from=${WEBNT_IMAGE:-/image}
        if [[ ! -f $from ]]; then
            from=$data/windows.esd
            python3 "$here/fetch.py" "$language" "$from" | progress
        fi
        pro_edition "$from"
        "$here/pntsetup" add "$from" "$edition" "$to" x86 "$root" | progress || { rm -f "$data/windows.esd"; exit 1; }
        rm -f "$data/windows.esd"
    fi
    # The kernel looks for ntdll.dll: that comes when all the rest is there.
    mv "$to/Windows/SysWOW64/ntdll.dll" "$data/ntdll32"
    cp -af "$to/." "$root/"
    mv "$data/ntdll32" "$root/Windows/SysWOW64/ntdll.dll"
    rm -rf "$to"
    echo "32-bit programs can run now."
    ;;
setup)
    secrets_of_page
    look_at_system
    options=()
    if [[ ${WEBNT_LOCAL:-} ]]; then options=(--host-folder "${WEBNT_HOST:-/host}"); fi
    exec python3 "$here/web/desktop/setup.py" "$data" --entry "$here/entry.sh" "${port[@]}" "${options[@]}"
    ;;
run)
    [[ -d $root ]] || { echo "There is no Windows yet." >&2; exit 1; }
    system=$root/Windows/System32
    cp "$here/pntshell.exe" "$here/pntaudio.dll" "$here/pntd3d.dll" "$system/"  # those of this version
    narrow=$root/Windows/SysWOW64
    if [[ -f $narrow/ntdll.dll ]]; then  # a root made before 1.1 has no part for 32-bit programs
        cp "$here/pntshell.exe" "$narrow/"
        cp "$here/pntaudio32.dll" "$narrow/pntaudio.dll"
        cp "$here/pntd3d32.dll" "$narrow/pntd3d.dll"
    fi
    ln -sfn "$here/pocketnt" "$data/pocketnt"
    ln -sfn "$here/pntgpu" "$data/pntgpu"
    secrets_of_page
    export WEBNT_SESSION=webnt
    set -m  # the desktop and all it starts are a group of their own, which ends with this
    "$here/scripts/run_desktop_x64.sh" "$data" "${port[@]}" &
    desktop=$!
    trap 'kill -TERM -- -$desktop 2>/dev/null || true' TERM INT
    ended=0
    wait $desktop || ended=$?
    echo "The desktop has ended ($ended)."
    ;;
*)
    echo "usage: serve | run | setup | local LANGUAGE | download LANGUAGE | image | edge | x86 | installed" >&2
    exit 2
    ;;
esac
